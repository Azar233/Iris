#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include "app/EditorUi.h"
#include "app/EditorDomain.h"
#include <cfloat>
#include "asset/BuiltinModels.h"
#include "io/AssimpImporter.h"
#include "io/ObjLoader.h"
#include <glm/ext/matrix_transform.hpp>
#include <iomanip>
#include <fstream>

namespace {
const char* diagnosticScopeName(ModelDiagnosticScope scope) {
    switch (scope) {
        case ModelDiagnosticScope::File:
            return "File";
        case ModelDiagnosticScope::Node:
            return "Node";
        case ModelDiagnosticScope::Mesh:
            return "Mesh";
        case ModelDiagnosticScope::Material:
            return "Material";
        case ModelDiagnosticScope::Texture:
            return "Texture";
    }
    return "Unknown";
}

const char* diagnosticSeverityName(ModelDiagnosticSeverity severity) {
    switch (severity) {
        case ModelDiagnosticSeverity::Info:
            return "Info";
        case ModelDiagnosticSeverity::Warning:
            return "Warning";
        case ModelDiagnosticSeverity::Error:
            return "Error";
    }
    return "Unknown";
}
} // namespace

void Application::updateImports(bool& frameStarterModel) {
    if (!droppedModelPaths_.empty() && !pendingModelImport_.has_value()) {
        const std::filesystem::path dropped = std::move(droppedModelPaths_.front());
        droppedModelPaths_.pop_front();
        EditorCommand command{EditorCommandType::ImportModelAsset};
        command.text = dropped.generic_u8string();
        editorSession_.request(std::move(command));
        processEditorCommands();
    }
    updateModelLoad();
    if (frameStarterModel && !pendingModelImport_) {
        frameStarterModel = false;
        if (model_ && !lastLoadFailed_) camera_.setOrbitState(EditorDomain::basicWorkspaceCamera());
    }
}

void Application::discoverModels() {
    std::string error;
    if (!workspaceAssets_.refresh(sourceRoot_, error)) {
        statusMessage_ = error;
        return;
    }
    if (!workspaceProject_ && !standaloneAssetRoot_.empty() && !standaloneAssets_.refresh({}, error))
        statusMessage_ = error;
    updateWorkspaceAssetViews();
}

bool Application::loadModel(const std::filesystem::path& path, bool append) {
    if (pendingModelImport_.has_value()) {
        statusMessage_ = "A model is already loading; wait for it to finish before starting another import.";
        return false;
    }

    try {
        const auto resolved = resolvePath(path);
        const ModelImporter* importer = findImporter(resolved);
        if (importer == nullptr) {
            throw std::runtime_error("No model importer supports: " + resolved.string());
        }

        std::error_code fileSizeError;
        const std::uintmax_t fileSize = std::filesystem::file_size(resolved, fileSizeError);
        modelDiagnostics_.clear();
        modelDiagnostics_.push_back(ModelDiagnostic{
            ModelDiagnosticScope::File, ModelDiagnosticSeverity::Info, resolved.filename().string(),
            "CPU asset import started; the current scene will remain active until validation succeeds."});
        const std::string pathString = resolved.string();
        std::snprintf(modelPathBuffer_.data(), modelPathBuffer_.size(), "%s", pathString.c_str());
        statusMessage_ = "Loading " + resolved.filename().string() + " on a background CPU task...";
        lastLoadFailed_ = false;
        std::cout << statusMessage_ << '\n';

        auto future = std::async(std::launch::async, [importer, resolved]() {
            const auto startedAt = std::chrono::steady_clock::now();
            ModelImportResult loaded = importer->load(resolved);
            loaded.cpuTimeMilliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startedAt).count();
            return loaded;
        });
        pendingModelImport_.emplace(PendingModelImport{resolved, std::move(future),
                                                       std::chrono::steady_clock::now(),
                                                       fileSizeError ? 0U : fileSize, append, sceneGeneration_});
        return true;
    } catch (const std::exception& error) {
        lastLoadFailed_ = true;
        statusMessage_ = std::string("Load failed: ") + error.what();
        modelDiagnostics_.clear();
        modelDiagnostics_.push_back(ModelDiagnostic{ModelDiagnosticScope::File, ModelDiagnosticSeverity::Error,
                                                    path.filename().string(), error.what()});
        std::cerr << statusMessage_ << '\n';
        return false;
    }
}

void Application::updateModelLoad() {
    if (!pendingModelImport_.has_value() ||
        pendingModelImport_->future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        return;
    }

    PendingModelImport pending = std::move(*pendingModelImport_);
    pendingModelImport_.reset();
    try {
        ModelImportResult loaded = pending.future.get();
        if (pending.generation != sceneGeneration_) return;
        finishModelLoad(pending.path, std::move(loaded), pending.append);
    } catch (const std::exception& error) {
        if (pending.generation != sceneGeneration_) return;
        lastLoadFailed_ = true;
        lastLoadTotalMilliseconds_ =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pending.startedAt).count();
        statusMessage_ = "Load failed; current scene preserved: " + std::string(error.what());
        modelDiagnostics_.clear();
        modelDiagnostics_.push_back(ModelDiagnostic{ModelDiagnosticScope::File, ModelDiagnosticSeverity::Error,
                                                    pending.path.filename().string(), error.what()});
        std::cerr << statusMessage_ << '\n';
    }
}

void Application::finishModelLoad(const std::filesystem::path& path, ModelImportResult loaded, bool append) {
    const auto gpuUploadStartedAt = std::chrono::steady_clock::now();
    const glm::vec3 modelBoundsMin = loaded.model.boundsMin;
    const glm::vec3 modelBoundsMax = loaded.model.boundsMax;
    const glm::vec3 extent = modelBoundsMax - modelBoundsMin;
    const float maximumExtent = std::max({extent.x, extent.y, extent.z});
    if (!std::isfinite(maximumExtent) || maximumExtent <= 1e-8f) {
        throw std::runtime_error("Model bounds are empty or degenerate");
    }

    std::vector<TextureUploadWarning> textureWarnings;
    auto newModel = std::make_unique<GpuModel>(std::move(loaded.model), renderer_->textureCache(), textureWarnings);

    lastCpuImportMilliseconds_ = loaded.cpuTimeMilliseconds;
    lastGpuUploadMilliseconds_ =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gpuUploadStartedAt).count();
    lastLoadTotalMilliseconds_ = lastCpuImportMilliseconds_ + lastGpuUploadMilliseconds_;
    lastLoadFailed_ = false;
    modelDiagnostics_ = std::move(loaded.diagnostics);
    for (auto& warning : textureWarnings) {
        modelDiagnostics_.push_back(ModelDiagnostic{ModelDiagnosticScope::Texture, ModelDiagnosticSeverity::Warning,
                                                    std::move(warning.textureName), std::move(warning.message)});
    }

    if (append && (model_ || emptySceneSession_ || loadedSceneDocument_ || !scene_.entities().empty())) {
        // GPU resources are owned by the scene session, including shared duplicates.
        const auto* gpu = newModel.get();
        importedModels_.emplace(gpu->sourceData().get(), std::move(newModel));
        selectEntity(scene_.createEntity(path.filename().u8string(), gpu->sourceData(), path.generic_u8string()));
        SceneEntity* entity = scene_.find(selectedSceneEntity_);
        entity->transform.assetTransform =
            glm::scale(glm::mat4(1.0f), glm::vec3(1.4f / maximumExtent)) *
            glm::translate(glm::mat4(1.0f), -0.5f * (modelBoundsMin + modelBoundsMax));
        entity->transform.translation.x =
            1.7f * static_cast<float>(importedModels_.size() - (emptySceneSession_ ? 1 : 0));
        statusMessage_ = "Added " + path.filename().u8string() + " to scene";
        std::cout << statusMessage_ << " (entities: " << scene_.size() << ")\n";
        return;
    }
    emptySceneSession_ = false;
    loadedSceneDocument_ = false;
    currentScenePath_.clear();
    scene_.clear();
    importedModels_.clear();
    model_ = std::move(newModel);
    currentModelPath_ = path;
    loadedMeshCount_ = model_->meshCount();
    loadedSubmeshCount_ = model_->submeshCount();
    loadedTransparentSubmeshCount_ = model_->transparentSubmeshCount();
    loadedVertexCount_ = model_->vertexCount();
    loadedTriangleCount_ = model_->triangleCount();
    loadedMaterialCount_ = model_->materialCount();
    loadedTextureCount_ = model_->textureCount();
    loadedDecodedTextureCount_ = model_->loadedTextureCount();
    loadedFallbackTextureCount_ = model_->fallbackTextureCount();
    loadedTextureMemoryBytes_ = model_->textureMemoryBytes();
    animationClipIndex_ = 0U;
    if (!animationTimeFixed_) animationTimeSeconds_ = 0.0f;
    if (model_->hasSkinning()) {
        animationEnabled_ =
            animationDemoEnabled_ || std::getenv("MYRENDERER_ANIMATION") == nullptr || animationEnabled_;
        rendererSettings_.showGrid = false;
        rendererSettings_.showAxes = false;
        showGroundPlane_ = false;
        rendererSettings_.skyboxEnabled = false;
        rendererSettings_.backgroundColor = glm::vec3(0.012f, 0.016f, 0.026f);
        rendererSettings_.bloom = false;
        rendererSettings_.shadowsEnabled = false;
        camera_.setOrbitPose(glm::vec3(0.0f, 0.6f, 0.0f), 0.0f, 4.0f, 3.6f, 38.0f);
    }
    modelCenter_ = 0.5f * (modelBoundsMin + modelBoundsMax);
    modelNormalizationScale_ = 1.4f / maximumExtent;
    resetObjectTransform();
    const bool loadedPrismFixture = lowercase(path.filename().string()) == "prism_spectrum.gltf";
    const bool loadedGlassVolumeFixture = lowercase(path.filename().string()) == "glass_volume_sphere.gltf";
    const bool wasGlassVolumeDemo = glassVolumeDemoEnabled_;
    if (loadedPrismFixture || loadedGlassVolumeFixture) {
        lightStressDemoEnabled_ = false;
        instanceStressDemoEnabled_ = false;
        rendererSettings_.instanceOptimizationEnabled = false;
        rendererSettings_.localLights.clear();
    }
    if (loadedPrismFixture) {

    } else {

        glassVolumeDemoEnabled_ = loadedGlassVolumeFixture;
        if (loadedGlassVolumeFixture) {
            modelPosition_ =
                glassCausticsDemoEnabled_ ? glm::vec3(0.0f, 0.0f, 0.0f) : glm::vec3(-0.46f, 0.0f, 0.0f);
            showComparisonObject_ = !glassCausticsDemoEnabled_;
            showGroundPlane_ = glassCausticsDemoEnabled_;
            rendererSettings_.showGrid = false;
            rendererSettings_.showAxes = false;
            rendererSettings_.backgroundColor =
                glassCausticsDemoEnabled_ ? glm::vec3(0.0015f, 0.0020f, 0.0030f) : glm::vec3(0.018f, 0.022f, 0.03f);
            rendererSettings_.environmentIntensity = glassCausticsDemoEnabled_ ? 0.38f : 0.85f;
            rendererSettings_.skyboxEnabled = !glassCausticsDemoEnabled_;
            rendererSettings_.volumeGlassOverrideEnabled = true;
            applyVolumeGlassPreset(volumeGlassPreset_);
            rendererSettings_.causticsEnabled = glassCausticsDemoEnabled_;
            rendererSettings_.causticsMode = CausticsMode::LightSpace;
            rendererSettings_.causticsStrength = 2.4f;
            rendererSettings_.causticsScale = 1.15f;
            rendererSettings_.causticsDirection =
                glassCausticsDemoEnabled_ ? glm::vec3(-0.62f, 0.0f, 0.18f) : glm::vec3(0.0f);
            rendererSettings_.causticsSharpness = 0.78f;
            rendererSettings_.coloredTransmissionShadowsEnabled = true;
            if (const char* value = std::getenv("MYRENDERER_CAUSTICS")) {
                rendererSettings_.causticsEnabled = std::atoi(value) != 0;
            }
            if (const char* value = std::getenv("MYRENDERER_CAUSTICS_MODE")) {
                rendererSettings_.causticsMode =
                    std::atoi(value) == 0 ? CausticsMode::Projector : CausticsMode::LightSpace;
            }
            if (const char* value = std::getenv("MYRENDERER_TRANSMISSION_SHADOWS")) {
                rendererSettings_.coloredTransmissionShadowsEnabled = std::atoi(value) != 0;
            }
            if (const char* value = std::getenv("MYRENDERER_TRANSMISSION")) {
                rendererSettings_.transmissionEnabled = std::atoi(value) != 0;
            }
            if (const char* value = std::getenv("MYRENDERER_DISPERSION_ENABLED")) {
                rendererSettings_.dispersionEnabled = std::atoi(value) != 0;
            }
            if (const char* value = std::getenv("MYRENDERER_DISPERSION")) {
                rendererSettings_.dispersionStrength = std::clamp(std::strtof(value, nullptr), 0.0f, 2.5f);
            }
            if (const char* value = std::getenv("MYRENDERER_IOR")) {
                rendererSettings_.indexOfRefractionOverride = std::clamp(std::strtof(value, nullptr), 1.0f, 3.0f);
            }
            groundColor_ = glassCausticsDemoEnabled_ ? glm::vec3(0.82f, 0.84f, 0.88f) : groundColor_;
            camera_.setOrbitPose(glassCausticsDemoEnabled_ ? glm::vec3(0.0f, -0.12f, 0.0f) : glm::vec3(0.0f),
                                 glassCausticsDemoEnabled_ ? -12.0f : 0.0f,
                                 glassCausticsDemoEnabled_ ? 30.0f : 0.0f, glassCausticsDemoEnabled_ ? 3.4f : 3.35f,
                                 38.0f);
        } else {
            if (wasGlassVolumeDemo) {
                showComparisonObject_ = false;
                showGroundPlane_ = true;
                rendererSettings_.showGrid = true;
                rendererSettings_.showAxes = true;
                rendererSettings_.volumeGlassOverrideEnabled = false;
                rendererSettings_.causticsEnabled = false;
                rendererSettings_.skyboxEnabled = true;
            }
            glassCausticsDemoEnabled_ = false;
            if (instanceStressDemoEnabled_) {
                activateInstanceStressPreset(false);
            } else if (lightStressDemoEnabled_) {
                activateLightStressPreset(false);
            } else {
                camera_.reset();
            }
        }
    }

    rebuildSceneEntities();
    if (sceneFoundationDemoEnabled_) {
        camera_.setOrbitPose(glm::vec3(0.0f, -0.05f, 0.0f), -18.0f, 24.0f, 8.8f, 42.0f);
        rendererSettings_.showGrid = false;
        rendererSettings_.showAxes = false;
        showGroundPlane_ = true;
        groundOffset_ = -0.82f;
    }
    const std::string pathString = currentModelPath_.string();
    std::snprintf(modelPathBuffer_.data(), modelPathBuffer_.size(), "%s", pathString.c_str());
    statusMessage_ = "Loaded " + currentModelPath_.filename().string() + " (" + std::to_string(loadedMeshCount_) +
                     " mesh, " + std::to_string(loadedSubmeshCount_) + " submesh, " +
                     std::to_string(loadedTransparentSubmeshCount_) + " transparent, " +
                     std::to_string(loadedVertexCount_) + " vertices, " + std::to_string(loadedTriangleCount_) +
                     " triangles, " + std::to_string(loadedMaterialCount_) + " materials, " +
                     std::to_string(loadedTextureCount_) + " textures, " +
                     std::to_string(loadedDecodedTextureCount_) + " decoded, " +
                     std::to_string(loadedFallbackTextureCount_) + " fallback; " +
                     std::to_string(model_->jointCount()) + " joints, " + std::to_string(model_->animationCount()) +
                     " animations; " + std::to_string(static_cast<int>(lastLoadTotalMilliseconds_)) + " ms)";
    std::cout << statusMessage_ << '\n';
    for (const ModelDiagnostic& diagnostic : modelDiagnostics_) {
        if (diagnostic.severity == ModelDiagnosticSeverity::Info) {
            continue;
        }
        std::cout << diagnosticSeverityName(diagnostic.severity) << " [" << diagnosticScopeName(diagnostic.scope)
                  << "] " << diagnostic.context << ": " << diagnostic.message << '\n';
    }
}

void Application::queueDroppedFiles(int count, const char** paths) {
    if (count <= 0 || paths == nullptr) {
        return;
    }
    for (int index = 0; index < count; ++index) {
        const std::filesystem::path candidate = std::filesystem::u8path(paths[index]);
        const auto extension = lowercase(candidate.extension().string());
        if (extension == ".myscene" || extension == ".shaderscene" || extension == ".shadermaterial" ||
            extension == ".renderjob" || extension == workspaceProjectExtension) {
            EditorCommand command{extension != ".renderjob" ? EditorCommandType::OpenSceneAsset
                                                            : EditorCommandType::SelectRenderJobAsset};
            command.text = candidate.generic_u8string();
            editorSession_.request(std::move(command));
        } else if (findImporter(candidate) != nullptr) {
            droppedModelPaths_.push_back(candidate);
        }
    }
    statusMessage_ = "Dropped resources queued for shared Scene / Model / Job commands.";
}

const ModelImporter* Application::findImporter(const std::filesystem::path& path) const {
    for (const auto& importer : importers_) {
        if (importer->supports(path)) {
            return importer.get();
        }
    }
    return nullptr;
}

std::filesystem::path Application::resolvePath(const std::filesystem::path& path) const {
    if (path.empty()) {
        throw std::runtime_error("Model path is empty");
    }
    if (std::filesystem::exists(path)) {
        return std::filesystem::absolute(path).lexically_normal();
    }
    const auto fromSource = sourceRoot_ / path;
    if (std::filesystem::exists(fromSource)) {
        return std::filesystem::absolute(fromSource).lexically_normal();
    }
    const auto byFilename = sourceRoot_ / "assets" / "models" / path.filename();
    if (std::filesystem::exists(byFilename)) {
        return std::filesystem::absolute(byFilename).lexically_normal();
    }
    return std::filesystem::absolute(path).lexically_normal();
}

std::filesystem::path Application::nextScreenshotPath() const {
    const std::filesystem::path directory = sourceRoot_ / ".local" / "captures";
    const std::string stem = currentModelPath_.empty() ? "viewport" : currentModelPath_.stem().string();
    for (std::size_t sequence = 1; sequence < 10000U; ++sequence) {
        const std::filesystem::path candidate = directory / (stem + "_" + std::to_string(sequence) + ".png");
        if (!std::filesystem::exists(candidate)) {
            return candidate;
        }
    }
    return directory / (stem + "_latest.png");
}

void Application::drawDiagnostics() {
    if (modelDiagnostics_.empty()) {
        ImGui::TextDisabled("No import diagnostics.");
        return;
    }

    if (!ImGui::TreeNodeEx(EditorUi::label("Import diagnostics"), ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    static constexpr std::array<ModelDiagnosticScope, 5> scopes{
        ModelDiagnosticScope::File, ModelDiagnosticScope::Node, ModelDiagnosticScope::Mesh,
        ModelDiagnosticScope::Material, ModelDiagnosticScope::Texture};
    for (const ModelDiagnosticScope scope : scopes) {
        const std::size_t count = static_cast<std::size_t>(
            std::count_if(modelDiagnostics_.begin(), modelDiagnostics_.end(),
                          [scope](const ModelDiagnostic& diagnostic) { return diagnostic.scope == scope; }));
        if (count == 0U) {
            continue;
        }
        const std::string label = std::string(diagnosticScopeName(scope)) + " (" + std::to_string(count) + ")";
        if (!ImGui::TreeNode(label.c_str())) {
            continue;
        }
        for (std::size_t index = 0; index < modelDiagnostics_.size(); ++index) {
            const ModelDiagnostic& diagnostic = modelDiagnostics_[index];
            if (diagnostic.scope != scope) {
                continue;
            }
            ImGui::PushID(static_cast<int>(index));
            const ImVec4 color =
                diagnostic.severity == ModelDiagnosticSeverity::Error     ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                : diagnostic.severity == ModelDiagnosticSeverity::Warning ? ImVec4(1.0f, 0.75f, 0.25f, 1.0f)
                                                                          : ImVec4(0.45f, 0.72f, 1.0f, 1.0f);
            ImGui::TextColored(color, "%s%s%s", diagnosticSeverityName(diagnostic.severity),
                               diagnostic.context.empty() ? "" : " - ", diagnostic.context.c_str());
            ImGui::TextWrapped("%s", diagnostic.message.c_str());
            ImGui::Separator();
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    ImGui::TreePop();
}

void Application::releaseUnusedModels() {
    for (auto it = importedModels_.begin(); it != importedModels_.end();) {
        const ModelData* asset = it->first;
        const bool used = std::any_of(scene_.entities().begin(), scene_.entities().end(),
                                      [asset](const SceneEntity& entity) { return entity.model.get() == asset; });
        if (!used)
            it = importedModels_.erase(it);
        else
            ++it;
    }
}

const GpuModel* Application::gpuModelFor(const ModelData* asset) const {
    if (!asset) return nullptr;
    for (const auto* gpu : {model_.get(), groundModel_.get(), glassBackdropModel_.get()}) {
        if (gpu && gpu->sourceData().get() == asset) return gpu;
    }
    const auto found = importedModels_.find(asset);
    if (found == importedModels_.end()) throw std::logic_error("Scene asset has no GPU upload");
    return found->second.get();
}

std::vector<RenderItem> Application::buildRenderItems() const {
    std::vector<RenderItem> items;
    items.reserve(scene_.entities().size());
    for (const SceneEntity& entity : scene_.entities()) {
        if (entity.model == nullptr) continue;
        items.push_back(RenderItem{
            gpuModelFor(entity.model.get()),
            entity.worldTransform,
            entity.tint,
            entity.visible && entity.enabledByPreset,
            entity.castsShadow,
            entity.instanceCandidate,
            entity.id,
            entity.previousWorldTransform,
            entity.motionHistoryValid,
            entity.shaderMaterial,
            entity.model
        });
    }
    return items;
}
