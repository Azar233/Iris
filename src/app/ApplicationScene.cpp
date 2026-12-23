#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "app/EditorDomain.h"
#include "app/EditorUi.h"
#include "app/FileDialog.h"
#include "app/StatePaths.h"
#include "scene/SceneCapabilities.h"
#include "asset/BuiltinModels.h"
#include <fstream>
#include <set>
#include <glm/gtc/matrix_transform.hpp>

namespace {
SceneDocument makeBasicSceneDocument() {
    SceneDocument document;
    document.renderer = EditorDomain::basicWorkspaceRenderSettings();
    document.camera = EditorDomain::basicWorkspaceCamera();
    document.playback.animationPlaying = false;
    return document;
}
} // namespace

void Application::selectEntity(SceneEntityId id) {
    selectedSceneEntity_ = scene_.find(id) ? id : invalidSceneEntityId;
    focusObjectTab_ = true;
}

void Application::deleteSelectedEntity() {
    const auto id = selectedSceneEntity_;
    if (!scene_.destroyEntity(id)) return;
    cpuPreviewRestartRequested_ = true;
    renderer_->invalidateTemporalHistory();
    editedEntities_.erase(id);
    if (id == primaryEntity_) primaryEntity_ = invalidSceneEntityId;
    if (id == comparisonEntity_) {
        comparisonEntity_ = invalidSceneEntityId;
        showComparisonObject_ = false;
    }
    if (id == groundEntity_) {
        groundEntity_ = invalidSceneEntityId;
        showGroundPlane_ = false;
    }
    if (id == backdropEntity_) backdropEntity_ = invalidSceneEntityId;
    selectEntity(invalidSceneEntityId);
}

void Application::newEmptyScene() {

    // In-flight CPU work may finish, but its result belongs to the old generation.
    ++sceneGeneration_;
    droppedModelPaths_.clear();
    scene_.clear();
    importedModels_.clear();
    model_.reset();
    stressEntities_.clear();
    editedEntities_.clear();
    foundationDemoEntities_.clear();
    primaryEntity_ = comparisonEntity_ = groundEntity_ = backdropEntity_ = invalidSceneEntityId;
    selectEntity(invalidSceneEntityId);
    emptySceneSession_ = true;
    loadedSceneDocument_ = false;
    prismDemoPreviousState_.reset();
    prismDemoEnabled_ = glassVolumeDemoEnabled_ = glassCausticsDemoEnabled_ = false;
    lightStressDemoEnabled_ = instanceStressDemoEnabled_ = sceneFoundationDemoEnabled_ = false;
    animationDemoEnabled_ = animationEnabled_ = false;
    animationPlaying_ = false;
    animationTimeFixed_ = false;
    animationTimeSeconds_ = 0.0f;
    temporalMotionDemoEnabled_ = objectMotionDemoEnabled_ = false;
    autoRotate_ = showGroundPlane_ = showComparisonObject_ = false;
    prismCameraLocked_ = false;
    rendererSettings_ = RendererSettings{};
    currentModelPath_.clear();
    currentScenePath_.clear();
    modelPathBuffer_.fill(0);
    modelDiagnostics_.clear();
    pendingScreenshotPath_.clear();
    loadedMeshCount_ = loadedSubmeshCount_ = loadedTransparentSubmeshCount_ = 0;
    loadedVertexCount_ = loadedTriangleCount_ = loadedMaterialCount_ = loadedTextureCount_ = 0;
    loadedDecodedTextureCount_ = loadedFallbackTextureCount_ = loadedTextureMemoryBytes_ = 0;
    modelCenter_ = glm::vec3(0.0f);
    modelNormalizationScale_ = 1.0f;
    resetObjectTransform();
    camera_.reset();
    statusMessage_ =
        EditorUi::chinese ? "已新建空场景，可导入多个模型。" : "New empty scene. Import models to begin.";
}

SceneDocument Application::captureSceneDocument() const {
    SceneDocument document;
    document.camera = camera_.orbitState();
    document.renderer = rendererSettings_;
    document.playback.animationEnabled = animationEnabled_;
    document.playback.animationPlaying = animationPlaying_;
    document.playback.animationTimeSeconds = animationTimeSeconds_;
    document.playback.animationSpeed = animationSpeed_;
    document.playback.animationClipIndex = animationClipIndex_;
    document.playback.prismEnabled = prismDemoEnabled_;
    document.playback.prismCameraLocked = prismCameraLocked_;
    document.playback.prismPreset = prismOpticalPreset_;
    document.playback.prismParameters = prismParameters_;
    document.entities.reserve(scene_.size());
    for (const SceneEntity& source : scene_.entities()) {
        SceneDocumentEntity entity;
        entity.id = source.id;
        entity.name = source.name;
        entity.parent = source.parent;
        entity.modelResource = source.modelResource;
        if (entity.modelResource.empty() && source.model != nullptr && groundModel_ && source.model == groundModel_->sourceData()) {
            entity.modelResource = builtinGroundResource;
        } else if (entity.modelResource.empty() && source.model != nullptr &&
                   glassBackdropModel_ && source.model == glassBackdropModel_->sourceData()) {
            entity.modelResource = builtinGlassBackdropResource;
        } else if (entity.modelResource.empty() && source.model != nullptr && model_ && source.model == model_->sourceData()) {
            entity.modelResource = currentModelPath_.generic_u8string();
        } else if (entity.modelResource.empty() && source.model != nullptr) {
            const auto matching =
                std::find_if(scene_.entities().begin(), scene_.entities().end(), [&](const SceneEntity& candidate) {
                    return candidate.model == source.model && !candidate.modelResource.empty();
                });
            if (matching != scene_.entities().end()) entity.modelResource = matching->modelResource;
        }
        entity.transform = source.transform;
        entity.light = source.light;
        entity.rigidBody = source.rigidBody;
        entity.tint = source.tint;
        entity.shaderMaterial = source.shaderMaterial;
        entity.visible = source.visible && source.enabledByPreset;
        entity.castsShadow = source.castsShadow;
        entity.instanceCandidate = source.instanceCandidate;
        document.entities.push_back(std::move(entity));
    }
    return document;
}

bool Application::saveCurrentScene() {
    return currentScenePath_.empty() ? saveSceneAs() : saveSceneTo(currentScenePath_);
}

bool Application::saveSceneAs() {
    if (currentScenePath_.empty()) {
        const auto scene = createSceneDirectoryFromDialog();
        if (scene.empty()) return false;
        if (saveSceneTo(scene)) return true;
        removeNewWorkspaceSceneDirectory(scene);
        return false;
    }
    std::string dialogError;
    const auto selected = saveSceneFileDialog(currentScenePath_, dialogError);
    if (!selected.has_value()) {
        if (!dialogError.empty()) statusMessage_ = "Save scene failed: " + dialogError;
        return false;
    }
    std::filesystem::path path = *selected;
    if (path.extension().empty()) path += myRendererSceneExtension;
    return saveSceneTo(path);
}

std::filesystem::path Application::createSceneDirectoryFromDialog() {
    auto parent = sourceRoot_ / "assets" / "scenes";
    std::filesystem::path projectScenes;
    if (workspaceProject_) {
        projectScenes = workspaceProject_->content / "Scenes";
        std::error_code ec;
        const bool exists = std::filesystem::exists(projectScenes, ec);
        if (ec || (exists && (!std::filesystem::is_directory(projectScenes, ec) ||
                              std::filesystem::canonical(projectScenes, ec) != projectScenes))) {
            statusMessage_ = "Cannot use the project Content/Scenes folder.";
            return {};
        }
        parent = exists ? projectScenes : workspaceProject_->content;
    }
    std::string error;
    const auto selected = saveSceneFileDialog(parent / "Untitled.myscene", error, true);
    if (!selected) {
        if (!error.empty()) statusMessage_ = "New scene failed: " + error;
        return {};
    }
    if (workspaceProject_) {
        std::error_code ec;
        if (!std::filesystem::equivalent(selected->parent_path(), parent, ec) || ec) {
            statusMessage_ = "Enter a scene name in the suggested project folder.";
            return {};
        }
        std::filesystem::create_directory(projectScenes, ec);
        if (ec || std::filesystem::canonical(projectScenes, ec) != projectScenes ||
            !std::filesystem::is_directory(projectScenes, ec)) {
            statusMessage_ = "Cannot use the project Content/Scenes folder.";
            return {};
        }
        parent = projectScenes;
    } else {
        parent = selected->parent_path();
    }
    auto extension = selected->extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto name = extension == myRendererSceneExtension ? selected->stem() : selected->filename();
    std::filesystem::path scene;
    if (!createWorkspaceSceneDirectory(parent, name, scene, error)) statusMessage_ = "New scene failed: " + error;
    return scene;
}

void Application::newProjectSceneFromDialog() {
    const auto scene = createSceneDirectoryFromDialog();
    if (scene.empty()) return;
    std::string error;
    if (!saveSceneDocument(scene, makeBasicSceneDocument(), error)) {
        statusMessage_ = "New scene failed: " + error;
        removeNewWorkspaceSceneDirectory(scene);
        return;
    }
    if (!openScene(scene)) {
        removeNewWorkspaceSceneDirectory(scene);
        return;
    }
    discoverModels();
    contentFolder_ = scene.parent_path().lexically_relative(workspaceProject_->content.parent_path());
    selectedWorkspaceAsset_ = scene;
    selectedWorkspaceFolder_.clear();
    contentCategory_ = static_cast<int>(WorkspaceAssetCategory::Count);
    contentSearch_.fill(0);
    contentExtensionFilter_.clear();
    assetsPanelOpen_ = true;
    focusAssetsTab_ = true;
}

bool Application::saveSceneTo(const std::filesystem::path& path) {
    if (pendingModelImport_.has_value()) {
        statusMessage_ = "Wait for the current model import before saving the scene.";
        return false;
    }
    SceneDocument document = captureSceneDocument();
    for (const SceneDocumentEntity& entity : document.entities) {
        const SceneEntity* source = scene_.find(entity.id);
        if (source != nullptr && source->model != nullptr && entity.modelResource.empty()) {
            statusMessage_ = "Save scene failed: entity '" + entity.name + "' has no persistent model resource.";
            return false;
        }
    }
    std::error_code pathError;
    const std::filesystem::path absolute = std::filesystem::absolute(path, pathError).lexically_normal();
    std::string error;
    if (pathError || !saveSceneDocument(pathError ? path : absolute, document, error)) {
        statusMessage_ = "Save scene failed: " + (pathError ? pathError.message() : error);
        return false;
    }
    currentScenePath_ = absolute;
    rememberRecentScene(absolute);
    statusMessage_ = "Saved scene " + absolute.filename().u8string();
    if (workspaceProject_ || standaloneAssetRoot_ == absolute.parent_path()) discoverModels();
    std::cout << statusMessage_ << " (" << document.entities.size() << " entities)\n";
    return true;
}

void Application::openSceneFromDialog() {
    if (pendingModelImport_.has_value()) return;
    std::string dialogError;
    const auto selected = openSceneFileDialog(dialogError);
    if (selected.has_value()) {
        openScene(*selected);
    } else if (!dialogError.empty()) {
        statusMessage_ = "Open scene failed: " + dialogError;
    }
}

void Application::newProjectFromDialog() {
    std::string error;
    const auto selected = newProjectFileDialog(error);
    if (!selected) {
        if (!error.empty()) statusMessage_ = "New project failed: " + error;
        return;
    }
    const auto name = selected->stem();
    if (name.empty() || name == "." || name == "..") {
        statusMessage_ = "Choose a project name.";
        return;
    }
    const auto root = selected->parent_path() / name;
    const auto content = root / "Content";
    const auto scenes = content / "Scenes";
    std::filesystem::path scene;
    auto manifest = root / name;
    manifest += workspaceProjectExtension;
    std::error_code directoryError;
    if (!std::filesystem::create_directory(root, directoryError)) {
        statusMessage_ =
            directoryError ? "New project failed: " + directoryError.message() : "Project folder already exists.";
        return;
    }
    if (!std::filesystem::create_directories(scenes, directoryError) ||
        !createWorkspaceSceneDirectory(scenes, "Scene", scene, error) ||
        !saveSceneDocument(scene, makeBasicSceneDocument(), error) ||
        !writeNewWorkspaceProject(manifest, scene, error)) {
        statusMessage_ = "New project failed: " + (directoryError ? directoryError.message() : error);
        std::error_code cleanupError;
        removeNewWorkspaceSceneDirectory(scene);
        for (const auto& path : {manifest, scenes, content, root}) std::filesystem::remove(path, cleanupError);
        return;
    }
    openProject(manifest);
}

bool Application::openProject(const std::filesystem::path& path) {
    WorkspaceProject candidate;
    std::string error;
    if (!loadWorkspaceProject(path, candidate, error)) {
        statusMessage_ = "Open project failed: " + error;
        std::cerr << statusMessage_ << '\n';
        return false;
    }

    for (const auto& id : candidate.requiredRenderPlugins) {
        if (id != "iris.postprocess") {
            statusMessage_ = "Project requires a removed render plugin: " + id;
            return false;
        }
    }
    WorkspaceAssetCatalog catalog;
    if (!catalog.mountProjectContent(candidate.content, error)) {
        statusMessage_ = "Open project failed: " + error;
        std::cerr << statusMessage_ << '\n';
        return false;
    }
    if (!openScene(candidate.startupScene, false)) return false;
    workspaceProject_ = std::move(candidate);
    workspaceAssets_ = std::move(catalog);
    selectedWorkspaceAsset_.clear();
    selectedWorkspaceFolder_.clear();
    contentFolder_ = workspaceProject_->content.filename();
    contentCategory_ = static_cast<int>(WorkspaceAssetCategory::Count);
    contentSearch_.fill(0);
    contentExtensionFilter_.clear();
    focusAssetsTab_ = true;
    assetsPanelOpen_ = true;

    updateWorkspaceAssetViews();
    const auto name = workspaceProject_->manifest.stem().u8string();
    glfwSetWindowTitle(window_, ("Iris / " + name).c_str());
    statusMessage_ = "Opened project " + name;
    std::cout << statusMessage_ << '\n';
    return true;
}

bool Application::openScene(const std::filesystem::path& path, bool /*registerWorkspacePackage*/) {
    if (pendingModelImport_.has_value()) {
        statusMessage_ = "Wait for the current model import before opening a scene.";
        return false;
    }
    std::error_code pathError;
    const std::filesystem::path absolute = std::filesystem::absolute(path, pathError).lexically_normal();
    if (pathError) {
        statusMessage_ = "Open scene failed: " + pathError.message();
        return false;
    }
    auto extension = path.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == workspaceProjectExtension) return openProject(path);
    SceneDocument document;
    std::string documentError;
    if (!loadSceneDocument(absolute, document, documentError)) {
        statusMessage_ = "Open scene failed: " + documentError;
        return false;
    }
    if (!validateCoreRendererSettings(document.renderer, documentError)) {
        statusMessage_ = "Open scene failed; current scene preserved: " + documentError;
        return false;
    }
    if (document.playback.prismEnabled || !document.moduleId.empty()) {
        statusMessage_ = "Module/simulation workflows have been removed; current scene preserved.";
        return false;
    }

    struct PreparedModel {
        std::filesystem::path path;
        std::unique_ptr<GpuModel> model;
    };
    std::vector<PreparedModel> prepared;
    std::unordered_map<std::string, const GpuModel*> modelsByPath;
    std::unordered_map<std::string, std::string> resolvedResources;
    try {
        for (const SceneDocumentEntity& entity : document.entities) {
            if (entity.modelResource.empty() || entity.modelResource == builtinGroundResource ||
                entity.modelResource == builtinGlassBackdropResource) {
                continue;
            }
            const std::filesystem::path resolved = resolveSceneResource(entity.modelResource, absolute);
            const std::string key = resolved.generic_u8string();
            resolvedResources[entity.modelResource] = key;
            if (modelsByPath.count(key) != 0U) continue;
            if (!std::filesystem::is_regular_file(resolved)) {
                throw std::runtime_error("Missing model resource: " + resolved.string());
            }
            const ModelImporter* importer = findImporter(resolved);
            if (importer == nullptr) throw std::runtime_error("Unsupported model resource: " + resolved.string());
            ModelImportResult imported = importer->load(resolved);
            std::vector<TextureUploadWarning> warnings;
            auto gpu = std::make_unique<GpuModel>(std::move(imported.model), renderer_->textureCache(), warnings);
            const GpuModel* pointer = gpu.get();
            prepared.push_back(PreparedModel{resolved, std::move(gpu)});
            modelsByPath.emplace(key, pointer);
        }

        const auto modelFor = [&](const std::string& resource) -> std::shared_ptr<const ModelData> {
            if (resource.empty()) return nullptr;
            if (resource == builtinGroundResource) return groundModel_->sourceData();
            if (resource == builtinGlassBackdropResource) return glassBackdropModel_->sourceData();
            const auto resolved = resolvedResources.find(resource);
            if (resolved == resolvedResources.end()) return nullptr;
            const auto found = modelsByPath.find(resolved->second);
            return found == modelsByPath.end() ? nullptr : found->second->sourceData();
        };
        newEmptyScene();
        currentScenePath_ = absolute;
        loadedSceneDocument_ = true;
        emptySceneSession_ = false;
        rendererSettings_ = document.renderer;
        camera_.setOrbitState(document.camera);
        animationEnabled_ = document.playback.animationEnabled;
        animationPlaying_ = document.playback.animationPlaying;
        animationTimeSeconds_ = document.playback.animationTimeSeconds;
        animationSpeed_ = document.playback.animationSpeed;
        animationClipIndex_ = document.playback.animationClipIndex;
        editorSession_.requestActivity(animationPlaying_ ? EditorActivity::Preview : EditorActivity::Edit);
        editorSession_.requestPause(false);
        prismDemoEnabled_ = document.playback.prismEnabled;
        prismCameraLocked_ = document.playback.prismCameraLocked;
        prismOpticalPreset_ = document.playback.prismPreset;
        prismParameters_ = document.playback.prismParameters;

        if (!prepared.empty()) {
            currentModelPath_ = prepared.front().path;
            model_ = std::move(prepared.front().model);
            for (std::size_t index = 1; index < prepared.size(); ++index) {
                auto& gpu = prepared[index].model;
                importedModels_.emplace(gpu->sourceData().get(), std::move(gpu));
            }
        }
        for (const SceneDocumentEntity& saved : document.entities) {
            const std::string persistentResource = saved.modelResource.rfind("builtin:", 0U) == 0U
                                                       ? saved.modelResource
                                                       : resolvedResources[saved.modelResource];
            const SceneEntityId id =
                scene_.createEntityWithId(saved.id, saved.name, modelFor(saved.modelResource), persistentResource);
            if (id == invalidSceneEntityId) throw std::runtime_error("Could not restore scene entity ID");
            SceneEntity* entity = scene_.find(id);
            entity->transform = saved.transform;
            entity->light = saved.light;
            entity->rigidBody = saved.rigidBody;
            entity->tint = saved.tint;
            entity->shaderMaterial = saved.shaderMaterial;
            entity->visible = saved.visible;
            entity->enabledByPreset = true;
            entity->castsShadow = saved.castsShadow;
            entity->instanceCandidate = saved.instanceCandidate;
            editedEntities_.insert(id);
        }
        for (const SceneDocumentEntity& saved : document.entities) {
            if (saved.parent != invalidSceneEntityId && !scene_.setParent(saved.id, saved.parent)) {
                throw std::runtime_error("Could not restore scene hierarchy");
            }
        }
        scene_.updateWorldTransforms();
        selectedSceneEntity_ = document.entities.empty() ? invalidSceneEntityId : document.entities.front().id;
        showGroundPlane_ =
            std::any_of(document.entities.begin(), document.entities.end(), [](const SceneDocumentEntity& entity) {
                return entity.modelResource == builtinGroundResource && entity.visible;
            });

        loadedMeshCount_ = loadedSubmeshCount_ = loadedTransparentSubmeshCount_ = 0U;
        loadedVertexCount_ = loadedTriangleCount_ = loadedMaterialCount_ = loadedTextureCount_ = 0U;
        loadedDecodedTextureCount_ = loadedFallbackTextureCount_ = loadedTextureMemoryBytes_ = 0U;
        std::unordered_set<const GpuModel*> counted;
        for (const SceneEntity& entity : scene_.entities()) {
            const auto* gpu = gpuModelFor(entity.model.get());
            if (!gpu || gpu == groundModel_.get() || gpu == glassBackdropModel_.get() || !counted.insert(gpu).second)
                continue;
            loadedMeshCount_ += gpu->meshCount();
            loadedSubmeshCount_ += gpu->submeshCount();
            loadedTransparentSubmeshCount_ += gpu->transparentSubmeshCount();
            loadedVertexCount_ += gpu->vertexCount();
            loadedTriangleCount_ += gpu->triangleCount();
            loadedMaterialCount_ += gpu->materialCount();
            loadedTextureCount_ += gpu->textureCount();
            loadedDecodedTextureCount_ += gpu->loadedTextureCount();
            loadedFallbackTextureCount_ += gpu->fallbackTextureCount();
            loadedTextureMemoryBytes_ += gpu->textureMemoryBytes();
        }
        if (!currentModelPath_.empty()) {
            const std::string modelPath = currentModelPath_.string();
            std::snprintf(modelPathBuffer_.data(), modelPathBuffer_.size(), "%s", modelPath.c_str());
        }
        if (model_ != nullptr && model_->hasSkinning()) {
            animationClipIndex_ =
                std::min(animationClipIndex_, model_->animationCount() > 0U ? model_->animationCount() - 1U : 0U);
            model_->updateAnimation(animationEnabled_, animationClipIndex_, animationTimeSeconds_);
        }
        rememberRecentScene(absolute);
        statusMessage_ = "Opened scene " + absolute.filename().u8string() + " (" + std::to_string(scene_.size()) +
                         " entities, " + std::to_string(counted.size()) + " model assets)";

        std::cout << statusMessage_ << '\n';
        return true;
    } catch (const std::exception& exception) {
        statusMessage_ = "Open scene failed; current scene preserved: " + std::string(exception.what());
        std::cerr << statusMessage_ << '\n';
        return false;
    }
}

void Application::rememberRecentScene(const std::filesystem::path& path) {
    if (rasterSequenceMode_ || benchmarkMode_ || std::getenv("MYRENDERER_SMOKE_TEST")) return;
    std::ofstream stream(iris::stateFile("recent-scene", "MyRenderer.recent-scene"),
                         std::ios::binary | std::ios::trunc);
    if (stream) stream << path.generic_u8string();
}

std::filesystem::path Application::recentScenePath() const {
    std::ifstream stream(iris::stateFile("recent-scene", "MyRenderer.recent-scene"), std::ios::binary);
    std::string value;
    std::getline(stream, value);
    return value.empty() ? std::filesystem::path{} : std::filesystem::u8path(value);
}
