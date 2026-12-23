#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include "app/EditorDomain.h"
#include "app/WorkspaceFileActions.h"
#include "render/Shader.h"
#include <glm/gtc/matrix_transform.hpp>

void Application::processEditorCommands() {
    for (const EditorCommand& command : editorSession_.takeCommands()) {
        switch (command.type) {
            case EditorCommandType::NewScene:
                if (pendingModelImport_) {
                    statusMessage_ = "Wait for the current import before clearing the scene.";
                    break;
                }
                cpuPreviewTask_.cancel();
                cpuPreviewTaskId_ = 0U;
                cpuPreviewSingleFrameRefresh_ = false;
                cpuPreviewRestartRequested_ = true;
                editorSession_.requestActivity(EditorActivity::Edit);
                newEmptyScene();
                rendererSettings_ = EditorDomain::basicWorkspaceRenderSettings();
                camera_.setOrbitState(EditorDomain::basicWorkspaceCamera());
                break;
            case EditorCommandType::NewProjectScene:
                if (workspaceProject_ && !pendingModelImport_) newProjectSceneFromDialog();
                break;
            case EditorCommandType::OpenSceneDialog:
                openSceneFromDialog();
                break;
            case EditorCommandType::SaveScene:
                if (pendingModelImport_) {
                    statusMessage_ = "Wait for the current import before saving the scene.";
                    break;
                }
                if (command.text.empty())
                    saveCurrentScene();
                else
                    saveSceneTo(std::filesystem::u8path(command.text));
                break;
            case EditorCommandType::SaveSceneAs:
                if (pendingModelImport_) {
                    statusMessage_ = "Wait for the current import before saving the scene.";
                    break;
                }
                saveSceneAs();
                break;
            case EditorCommandType::ResetSceneModel:
                if (currentScenePath_.empty() && !currentModelPath_.empty() && !pendingModelImport_)
                    loadModel(currentModelPath_);
                else
                    statusMessage_ = "Reset model is unavailable for this scene.";
                break;
            case EditorCommandType::ApplyScenePreset: {
                static constexpr const char* scenes[] = {"06_prism_spectrum.myscene", "04_volume_glass.myscene",
                                                         "05_glass_caustics.myscene", "07_local_lights.myscene",
                                                         "08_instancing_lod.myscene"};
                if (command.value >= std::size(scenes)) {
                    statusMessage_ = "Unknown bundled Scene preset; current scene preserved.";
                    break;
                }
                openScene(sourceRoot_ / "assets/scenes/fixtures" / scenes[command.value]);
                break;
            }
            case EditorCommandType::SetCpuPreviewSettings:
                setCpuPreviewSettings(command);
                break;
            case EditorCommandType::RestartCpuPreview:
                cpuPreviewTask_.cancel();
                cpuPreviewTaskId_ = 0U;
                cpuPreviewRestartRequested_ = true;
                cpuPreviewSingleFrameRefresh_ = viewportRenderMode_ == 1 && cpuPreviewPaused_;
                break;
            case EditorCommandType::BackendChanged: {
                const auto backend = static_cast<EditorRenderBackend>(command.value);
                const int requested = backend == EditorRenderBackend::CpuPathTraced ? 1 : 0;

                renderer_->invalidateTemporalHistory();
                renderer_->clearBufferPreviews();
                if (viewportRenderMode_ == requested) break;
                viewportRenderMode_ = requested;
                if (viewportRenderMode_ == 0) {
                    cpuPreviewSingleFrameRefresh_ = false;
                    cpuPreviewTask_.cancel();
                    cpuPreviewTaskId_ = 0U;
                } else {
                    cpuPreviewRestartRequested_ = true;
                }
                break;
            }
            case EditorCommandType::ActivityChanged:
                activityChanged(command);
                break;
            case EditorCommandType::PauseChanged:
                cpuPreviewSingleFrameRefresh_ = false;
                cpuPreviewPaused_ = command.flag;
                cpuPreviewTask_.setPaused(command.flag);
                animationPlaying_ = !command.flag;
                if (!command.flag) {
                    animationTimeFixed_ = false;
                }
                editorSession_.setTaskStatus(command.flag ? "Paused" : "Previewing");
                break;
            case EditorCommandType::Step:
                cpuPreviewSingleFrameRefresh_ = viewportRenderMode_ == 1;
                animationPlaying_ = false;
                if (editorSession_.frame() < editorSession_.endFrame())
                    editorSession_.setFrame(editorSession_.frame() + 1);
                animationTimeSeconds_ = static_cast<float>(editorSession_.timeSeconds());
                animationTimeFixed_ = true;
                cpuPreviewRestartRequested_ = true;
                editorSession_.setTaskStatus("Stepped");
                break;
            case EditorCommandType::Reset:
                cpuPreviewSingleFrameRefresh_ = viewportRenderMode_ == 1;
                animationPlaying_ = false;
                editorSession_.setFrame(editorSession_.startFrame());
                animationTimeFixed_ = true;
                animationTimeSeconds_ = static_cast<float>(editorSession_.timeSeconds());
                cpuPreviewRestartRequested_ = true;
                editorSession_.setTaskStatus("Reset");
                break;
            case EditorCommandType::RenderFrame:
                if (viewportRenderMode_ == 0)
                    pendingScreenshotPath_ = nextScreenshotPath();
                else
                    exportCpuPreview();
                editorSession_.setTaskStatus("Frame requested");
                break;
            case EditorCommandType::RenderSequence:
            case EditorCommandType::SubmitRenderJob:
            case EditorCommandType::CancelRenderJob:
            case EditorCommandType::MoveRenderJobUp:
            case EditorCommandType::MoveRenderJobDown:
            case EditorCommandType::RemoveRenderJob:
            case EditorCommandType::RetryRenderJob:
                statusMessage_ = "Persistent render queue removed; use IrisBatch for sequences.";
                break;
            case EditorCommandType::RefreshAssetCatalog: {
                const auto& catalog =
                    !workspaceProject_ && !standaloneAssetRoot_.empty() ? standaloneAssets_ : workspaceAssets_;
                const auto previousGeneration = catalog.generation();
                discoverModels();
                if (catalog.generation() != previousGeneration) {
                    statusMessage_ =
                        "Workspace asset catalog refreshed: " + std::to_string(catalog.records().size()) +
                        " indexed asset(s).";
                }
                break;
            }
            case EditorCommandType::OpenSceneAsset:
                openScene(std::filesystem::u8path(command.text));
                break;
            case EditorCommandType::ImportModelAsset:
                loadModel(std::filesystem::u8path(command.text), true);
                break;
            case EditorCommandType::SelectRenderJobAsset:
                selectRenderJobAsset(command);
                break;
            case EditorCommandType::AddLightEntity: {
                if (command.value > 1U || pendingModelImport_.has_value() ||
                    scene_.lightEntityCount() + rendererSettings_.localLights.size() >= 64U) {
                    statusMessage_ = "Cannot add light: import in progress or local light limit (64).";
                    break;
                }
                SceneLightComponent light;
                light.type = static_cast<LocalLightType>(command.value);
                const auto id = scene_.createLightEntity(
                    light.type == LocalLightType::Spot ? "Spot Light" : "Point Light", light);
                if (auto* entity = scene_.find(id))
                    entity->transform.translation = modelPosition_ + glm::vec3(0, 2.2f, 1.0f);
                scene_.updateWorldTransforms();
                selectEntity(id);
                cpuPreviewRestartRequested_ = true;
                renderer_->invalidateTemporalHistory();
                statusMessage_ = "Added editable light entity.";
                break;
            }
            case EditorCommandType::SetLightEntitySettings: {
                auto* entity = scene_.find(static_cast<SceneEntityId>(command.entity));
                SceneLightComponent light;
                light.type = static_cast<LocalLightType>(command.light.type);
                light.color = glm::vec3(command.light.color.x, command.light.color.y, command.light.color.z);
                light.range = command.light.range;
                light.intensity = command.light.intensity;
                light.outerAngleDegrees = command.light.outerAngleDegrees;
                if (!entity || !entity->light || !validSceneLight(light)) {
                    statusMessage_ = "Rejected invalid light parameters.";
                    break;
                }
                entity->light = light;

                cpuPreviewRestartRequested_ = true;
                renderer_->invalidateTemporalHistory();
                break;
            }
            case EditorCommandType::SetEntityTransform:
                setEntityTransform(command);
                break;
            case EditorCommandType::SetEntityTint: {
                SceneEntity* entity = scene_.find(static_cast<SceneEntityId>(command.entity));
                if (entity == nullptr || !std::isfinite(command.color.x) || !std::isfinite(command.color.y) ||
                    !std::isfinite(command.color.z)) {
                    statusMessage_ = "Inspector rejected an invalid entity tint.";
                    break;
                }
                entity->tint =
                    glm::vec3(std::clamp(command.color.x, 0.0f, 1.0f), std::clamp(command.color.y, 0.0f, 1.0f),
                              std::clamp(command.color.z, 0.0f, 1.0f));

                editedEntities_.insert(entity->id);
                cpuPreviewRestartRequested_ = true;
                if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                break;
            }
            case EditorCommandType::SetEntityCastsShadow:
                if (SceneEntity* entity = scene_.find(static_cast<SceneEntityId>(command.entity))) {
                    entity->castsShadow = command.flag;

                    editedEntities_.insert(entity->id);
                    cpuPreviewRestartRequested_ = true;
                    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                }
                break;
            case EditorCommandType::SetStageSettings:
                setStageSettings(command);
                break;
            case EditorCommandType::SetMaterialSettings:
                setMaterialSettings(command);
                break;
            case EditorCommandType::SetDirectionalLightSettings:
                setDirectionalLightSettings(command);
                break;
            case EditorCommandType::SetPbrEnvironmentSettings:
                setPbrEnvironmentSettings(command);
                break;
            case EditorCommandType::RetryShaderReload: {
                const auto revision = renderer_->historyInvalidationRevision();
                const bool accepted = renderer_->reloadShaderResources(true, &rendererSettings_);
                statusMessage_ = renderer_->shaderReloadStatus();
                if ((std::getenv("MYRENDERER_SHADER_TRANSACTION_UI_RETRY") ||
                     std::getenv("IRIS_SHADER_PACKAGE_RELOAD_UI_RETRY")) &&
                    !accepted && renderer_->historyInvalidationRevision() == revision) {
                    shaderRetryInteractionComplete_ = true;
                    std::cout << "Shader transaction retry UI interaction: PASS\n";
                }
                break;
            }
            case EditorCommandType::OpenWorkspaceSource:
            case EditorCommandType::OpenWorkspaceDirectory: {
                WorkspaceFileRequest request;
                std::string error;
                const bool directory = command.type == EditorCommandType::OpenWorkspaceDirectory;
                const bool opened =
                    prepareWorkspaceFileRequest(std::filesystem::u8path(command.text), directory, request, error) &&
                    launchWorkspaceFileRequest(request, error);
                statusMessage_ = opened ? "Opened " + request.target.u8string() : "Workspace open failed: " + error;
                break;
            }
            case EditorCommandType::SetPostProcessingSettings:
                setPostProcessingSettings(command);
                break;
            case EditorCommandType::SetRasterizationSettings:
                setRasterizationSettings(command);
                break;
            case EditorCommandType::SetCameraSettings: {
                const auto& settings = command.camera;
                if (!std::isfinite(settings.fieldOfViewDegrees) || settings.fieldOfViewDegrees < 15.0f ||
                    settings.fieldOfViewDegrees > 90.0f || !std::isfinite(settings.farPlane) ||
                    settings.farPlane < 100.0f || settings.farPlane > 2000.0f) {
                    statusMessage_ = "Inspector rejected invalid Camera settings.";
                    break;
                }
                camera_.setFieldOfView(settings.fieldOfViewDegrees);
                camera_.setFarPlane(settings.farPlane);
                cpuPreviewRestartRequested_ = true;
                if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                break;
            }
            case EditorCommandType::SetRuntimeSettings: {
                const auto& settings = command.runtime;
                applyVsync(settings.vsync);
                rendererSettings_.shaderHotReloadEnabled = settings.shaderHotReloadEnabled;
                break;
            }
            case EditorCommandType::SetGlassSettings:
                setGlassSettings(command);
                break;
            case EditorCommandType::SetInstanceSettings: {
                const auto& instance = command.instance;
                // Culling and LOD stay dormant while batching is off, exactly like the
                // disabled control group in the Inspector, so the payload is applied
                // as submitted instead of being rejected.
                rendererSettings_.instanceOptimizationEnabled = instance.instanceOptimizationEnabled;
                rendererSettings_.frustumCullingEnabled = instance.frustumCullingEnabled;
                rendererSettings_.lodSelectionEnabled = instance.lodSelectionEnabled;
                if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                break;
            }
            case EditorCommandType::FrameCamera: {
                const auto target = static_cast<EditorCameraFrameTarget>(command.value);
                if (command.value > static_cast<std::uint64_t>(EditorCameraFrameTarget::Model)) {
                    statusMessage_ = "Inspector rejected an unknown camera frame target.";
                    break;
                }
                frameCamera(target);
                break;
            }
            case EditorCommandType::SetEntityShaderMaterial:
            case EditorCommandType::SetWaterSettings:
            case EditorCommandType::SetShadingSettings:
            case EditorCommandType::RecompileShaderScene:
            case EditorCommandType::SetShaderSceneParameter:
            case EditorCommandType::SetShaderSceneHistoryPolicy:
            case EditorCommandType::ResetShaderSceneHistory:
            case EditorCommandType::SetRenderPluginParameter:
            case EditorCommandType::RebuildRenderPluginResources:
            case EditorCommandType::SetRenderPluginEnabled:
            case EditorCommandType::SetRenderPipelineMode:
            case EditorCommandType::SetCausticsSettings:
            case EditorCommandType::SetAtmosphereSettings:
                statusMessage_ = "This peripheral workflow has been removed; current scene preserved.";
                break;
            case EditorCommandType::SetActiveModule:
            case EditorCommandType::SetModuleParameter:
            case EditorCommandType::SetModuleSeed:
                statusMessage_ = "Module/simulation workflows have been removed; current scene preserved.";
                break;
            case EditorCommandType::DuplicateEntity:
                if (const auto* source = scene_.find(command.entity); source && source->rigidBody) {
                    std::size_t total = 0, dynamic = 0;
                    for (const auto& entity : scene_.entities())
                        if (entity.rigidBody) {
                            ++total;
                            if (entity.rigidBody->type == RigidBodyType::Dynamic) ++dynamic;
                        }
                    if (total >= 128 || (source->rigidBody->type == RigidBodyType::Dynamic && dynamic >= 16)) {
                        statusMessage_ = "Physics body limit reached.";
                        break;
                    }
                }
                if (const auto* source = scene_.find(command.entity);
                    source && source->light &&
                    scene_.lightEntityCount() + rendererSettings_.localLights.size() >= 64U) {
                    statusMessage_ = "Local light limit reached (64).";
                    break;
                }
                selectEntity(scene_.duplicateEntity(static_cast<SceneEntityId>(command.entity)));
                cpuPreviewRestartRequested_ = true;
                renderer_->invalidateTemporalHistory();
                break;
            case EditorCommandType::DeleteEntity:
                if (selectedSceneEntity_ == static_cast<SceneEntityId>(command.entity)) deleteSelectedEntity();
                break;
            case EditorCommandType::SetEntityVisibility:
                if (SceneEntity* entity = scene_.find(static_cast<SceneEntityId>(command.entity))) {
                    entity->visible = command.flag;

                    editedEntities_.insert(entity->id);
                    cpuPreviewRestartRequested_ = true;
                    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                }
                break;
            case EditorCommandType::SetEntityParent: {
                const auto childId = static_cast<SceneEntityId>(command.entity);
                const auto parentId = static_cast<SceneEntityId>(command.value);
                const SceneEntity* child = scene_.find(childId);
                if (child && child->rigidBody && parentId != invalidSceneEntityId) {
                    statusMessage_ = "Rigid bodies require root entities.";
                    break;
                }
                const SceneEntityId previousParent = child == nullptr ? invalidSceneEntityId : child->parent;
                if (child == nullptr || !scene_.setParent(childId, parentId)) {
                    statusMessage_ = "Scene rejected an invalid parent relationship.";
                    break;
                }
                if (previousParent != parentId) {

                    // A parent change affects the whole subtree, including temporal data.
                    for (const SceneEntity& candidate : scene_.entities()) {
                        SceneEntityId ancestor = candidate.id;
                        for (std::size_t depth = 0; depth < scene_.size(); ++depth) {
                            if (ancestor == childId) {
                                scene_.find(candidate.id)->motionHistoryValid = false;
                                break;
                            }
                            const SceneEntity* current = scene_.find(ancestor);
                            if (current == nullptr || current->parent == invalidSceneEntityId) break;
                            ancestor = current->parent;
                        }
                    }
                    editedEntities_.insert(childId);
                    cpuPreviewRestartRequested_ = true;
                    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
                }
                break;
            }
        }
    }
}

void Application::setCpuPreviewSettings(const EditorCommand& command) {
    const auto& settings = command.cpuPreview;
    if (settings.scaleMode < 0 || settings.scaleMode > 3 || settings.samplesPerPixel < 1 ||
        settings.samplesPerPixel > 4096 || settings.maxDepth < 1 || settings.maxDepth > 32 || settings.seed < 0 ||
        settings.output < 0 || settings.output > 7 || settings.atrousIterations < 1 ||
        settings.atrousIterations > 6) {
        statusMessage_ = "CPU Preview rejected invalid settings.";
        return;
    }
    const auto previous = cpuPreviewInputSignature(1, 1);
    cpuPreviewScaleMode_ = settings.scaleMode;
    cpuPreviewSamplesPerPixel_ = settings.samplesPerPixel;
    cpuPreviewMaxDepth_ = settings.maxDepth;
    cpuPreviewSeed_ = settings.seed;
    cpuPreviewOutput_ = settings.output;
    cpuPreviewDenoise_ = settings.denoise;
    cpuPreviewAtrousIterations_ = settings.atrousIterations;
    cpuPreviewTemporalDenoise_ = settings.temporalDenoise;
    cpuPreviewFireflyClamp_ = settings.fireflyClamp;
    cpuPreviewPowerWeightedLights_ = settings.powerWeightedLights;
    cpuPreviewGgxVndf_ = settings.ggxVndf;
    if (previous != cpuPreviewInputSignature(1, 1)) {
        cpuPreviewTask_.cancel();
        cpuPreviewTaskId_ = 0U;
        cpuPreviewRestartRequested_ = true;
        cpuPreviewSingleFrameRefresh_ = false;
    }
}

void Application::activityChanged(const EditorCommand& command) {
    const auto activity = static_cast<EditorActivity>(command.value);
    if (activity == EditorActivity::Edit) {
        cpuPreviewSingleFrameRefresh_ = false;
        cpuPreviewPaused_ = false;
        cpuPreviewTask_.setPaused(false);
        animationPlaying_ = false;
        editorSession_.setTaskStatus("Idle");
    } else if (activity == EditorActivity::Preview) {
        animationEnabled_ = true;
        animationPlaying_ = true;
        animationTimeFixed_ = false;
        editorSession_.setTaskStatus("Previewing");
    } else {
        editorSession_.setTaskStatus("Ready");
    }
}

void Application::selectRenderJobAsset(const EditorCommand& command) {
    RenderJob selectedJob;
    std::string error;
    if (!loadRenderJob(std::filesystem::u8path(command.text), selectedJob, error) ||
        !validateRenderJob(selectedJob, error)) {
        statusMessage_ = "Render Job rejected: " + error;
        return;
    }
    statusMessage_ = "Valid Render Job (" + selectedJob.renderer + "): " + command.text;
}

void Application::setEntityTransform(const EditorCommand& command) {
    SceneEntity* entity = scene_.find(static_cast<SceneEntityId>(command.entity));
    const auto finite = [](const EditorVector3Payload& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    };
    const bool scaleValid = command.transform.scale.x >= 0.01f && command.transform.scale.y >= 0.01f &&
                            command.transform.scale.z >= 0.01f && command.transform.scale.x <= 100.0f &&
                            command.transform.scale.y <= 100.0f && command.transform.scale.z <= 100.0f;
    if (entity == nullptr || !finite(command.transform.translation) || !finite(command.transform.rotationDegrees) ||
        !finite(command.transform.scale) || !scaleValid) {
        statusMessage_ = "Inspector rejected an invalid entity transform.";
        return;
    }
    if (entity->rigidBody) {
        try {
            validateRigidBody(
                *entity->rigidBody,
                glm::vec3(command.transform.translation.x, command.transform.translation.y,
                          command.transform.translation.z),
                glm::vec3(command.transform.rotationDegrees.x, command.transform.rotationDegrees.y,
                          command.transform.rotationDegrees.z),
                glm::vec3(command.transform.scale.x, command.transform.scale.y, command.transform.scale.z),
                entity->parent != invalidSceneEntityId, entity->light.has_value());
        } catch (const std::exception& failure) {
            statusMessage_ = failure.what();
            return;
        }
    }
    entity->transform.translation = glm::vec3(command.transform.translation.x, command.transform.translation.y,
                                              command.transform.translation.z);
    entity->transform.rotationDegrees =
        glm::vec3(command.transform.rotationDegrees.x, command.transform.rotationDegrees.y,
                  command.transform.rotationDegrees.z);
    entity->transform.scale =
        glm::vec3(command.transform.scale.x, command.transform.scale.y, command.transform.scale.z);

    editedEntities_.insert(entity->id);
    entity->motionHistoryValid = false;
    cpuPreviewRestartRequested_ = true;
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setStageSettings(const EditorCommand& command) {
    const auto& stage = command.stage;
    const bool valid = std::isfinite(stage.groundColor.x) && std::isfinite(stage.groundColor.y) &&
                       std::isfinite(stage.groundColor.z) && std::isfinite(stage.groundOffset) &&
                       stage.groundOffset >= -3.0f && stage.groundOffset <= 0.0f;
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid Stage settings.";
        return;
    }
    showGroundPlane_ = stage.groundReceiver;
    groundColor_ =
        glm::vec3(std::clamp(stage.groundColor.x, 0.0f, 1.0f), std::clamp(stage.groundColor.y, 0.0f, 1.0f),
                  std::clamp(stage.groundColor.z, 0.0f, 1.0f));
    groundOffset_ = stage.groundOffset;
    showComparisonObject_ = stage.comparisonObject;
    cpuPreviewRestartRequested_ = true;
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setMaterialSettings(const EditorCommand& command) {
    const auto& material = command.material;
    const bool valid = std::isfinite(material.baseColor.x) && std::isfinite(material.baseColor.y) &&
                       std::isfinite(material.baseColor.z) && std::isfinite(material.shininess) &&
                       material.shininess >= 1.0f && material.shininess <= 256.0f;
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid Material settings.";
        return;
    }
    rendererSettings_.baseColor =
        glm::vec3(std::clamp(material.baseColor.x, 0.0f, 1.0f), std::clamp(material.baseColor.y, 0.0f, 1.0f),
                  std::clamp(material.baseColor.z, 0.0f, 1.0f));
    rendererSettings_.shininess = material.shininess;
    cpuPreviewRestartRequested_ = true;
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setDirectionalLightSettings(const EditorCommand& command) {
    const auto& lighting = command.directionalLight;
    const float directionLengthSquared = lighting.direction.x * lighting.direction.x +
                                         lighting.direction.y * lighting.direction.y +
                                         lighting.direction.z * lighting.direction.z;
    const bool valid = std::isfinite(directionLengthSquared) && directionLengthSquared > 1.0e-6f &&
                       std::isfinite(lighting.ambientStrength) && std::isfinite(lighting.diffuseStrength) &&
                       std::isfinite(lighting.specularStrength) && lighting.ambientStrength >= 0.0f &&
                       lighting.ambientStrength <= 1.0f && lighting.diffuseStrength >= 0.0f &&
                       lighting.diffuseStrength <= 2.0f && lighting.specularStrength >= 0.0f &&
                       lighting.specularStrength <= 2.0f;
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid Directional Light settings.";
        return;
    }
    rendererSettings_.lightDirection =
        glm::vec3(std::clamp(lighting.direction.x, -1.0f, 1.0f), std::clamp(lighting.direction.y, -1.0f, 1.0f),
                  std::clamp(lighting.direction.z, -1.0f, 1.0f));
    rendererSettings_.ambientStrength = lighting.ambientStrength;
    rendererSettings_.diffuseStrength = lighting.diffuseStrength;
    rendererSettings_.specularStrength = lighting.specularStrength;
    cpuPreviewRestartRequested_ = true;
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setPbrEnvironmentSettings(const EditorCommand& command) {
    const auto& environment = command.pbrEnvironment;
    if (!std::isfinite(environment.environmentIntensity) || environment.environmentPreset < 0 ||
        environment.environmentPreset > 2 || environment.environmentIntensity < 0.0f ||
        environment.environmentIntensity > 2.0f || environment.shadowCascadeCount < 1 ||
        environment.shadowCascadeCount > 4 || !std::isfinite(environment.shadowCascadeSplitLambda) ||
        environment.shadowCascadeSplitLambda < 0.0f || environment.shadowCascadeSplitLambda > 1.0f) {
        statusMessage_ = "Inspector rejected invalid PBR environment settings.";
        return;
    }
    rendererSettings_.pbrEnabled = environment.pbrEnabled;
    rendererSettings_.iblEnabled = environment.iblEnabled;
    rendererSettings_.skyboxEnabled = environment.skyboxEnabled;
    rendererSettings_.environmentPreset = environment.environmentPreset;
    rendererSettings_.shadowsEnabled = environment.shadowsEnabled;
    rendererSettings_.shadowCascadeCount = environment.shadowCascadeCount;
    rendererSettings_.shadowCascadeSplitLambda = environment.shadowCascadeSplitLambda;
    rendererSettings_.shadowCascadeDebugView = environment.shadowCascadeDebugView;
    rendererSettings_.coloredTransmissionShadowsEnabled = environment.coloredTransmissionShadowsEnabled;
    rendererSettings_.environmentIntensity = environment.environmentIntensity;
    cpuPreviewRestartRequested_ = true;
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setPostProcessingSettings(const EditorCommand& command) {
    const auto& post = command.postProcessing;
    if (scene_.hasShaderMaterials() && post.temporalAaEnabled) {
        statusMessage_ = "ShaderMaterial does not support TAA";
        return;
    }
    const bool valid = post.temporalDebugView >= 0 && post.temporalDebugView <= 2 && post.ssaoRadius >= 0.05f &&
                       post.ssaoRadius <= 2.0f && post.ssaoBias >= 0.0f && post.ssaoBias <= 0.15f &&
                       post.ssaoStrength >= 0.1f && post.ssaoStrength <= 3.0f &&
                       post.temporalHistoryWeight >= 0.0f && post.temporalHistoryWeight <= 0.98f &&
                       post.bloomThreshold >= 0.1f && post.bloomThreshold <= 4.0f && post.bloomIntensity >= 0.0f &&
                       post.bloomIntensity <= 1.0f && post.exposure >= 0.1f && post.exposure <= 4.0f;
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid post-processing settings.";
        return;
    }
    // SSAO and TAA change the resolved HDR scene that history
    // reprojection reuses. Exposure, tone mapping and bloom are
    // applied after history resolution and must not reset it.
    const bool affectsHistory =
        post.ssaoEnabled != rendererSettings_.ssaoEnabled || post.ssaoRadius != rendererSettings_.ssaoRadius ||
        post.ssaoBias != rendererSettings_.ssaoBias || post.ssaoStrength != rendererSettings_.ssaoStrength ||
        post.temporalAaEnabled != rendererSettings_.temporalAaEnabled ||
        post.temporalHistoryWeight != rendererSettings_.temporalHistoryWeight;
    rendererSettings_.ssaoEnabled = post.ssaoEnabled;
    rendererSettings_.ssaoRadius = post.ssaoRadius;
    rendererSettings_.ssaoBias = post.ssaoBias;
    rendererSettings_.ssaoStrength = post.ssaoStrength;
    rendererSettings_.temporalAaEnabled = post.temporalAaEnabled;
    rendererSettings_.temporalHistoryWeight = post.temporalHistoryWeight;
    rendererSettings_.temporalDebugView = post.temporalDebugView;
    rendererSettings_.toneMapping = post.toneMapping;
    rendererSettings_.bloom = post.bloom;
    rendererSettings_.bloomThreshold = post.bloomThreshold;
    rendererSettings_.bloomIntensity = post.bloomIntensity;
    rendererSettings_.exposure = post.exposure;
    if (affectsHistory && renderer_ != nullptr) {
        renderer_->invalidateTemporalHistory();
    }
}

void Application::setRasterizationSettings(const EditorCommand& command) {
    const auto& raster = command.rasterization;
    const bool valid = (raster.msaaSamples == 1 || raster.msaaSamples == 4) &&
                       std::isfinite(raster.backgroundColor.x) && std::isfinite(raster.backgroundColor.y) &&
                       std::isfinite(raster.backgroundColor.z);
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid rasterization settings.";
        return;
    }
    rendererSettings_.wireframe = raster.wireframe;
    rendererSettings_.cullBackFaces = raster.cullBackFaces;
    rendererSettings_.normalMapping = raster.normalMapping;
    rendererSettings_.showGrid = raster.showGrid;
    rendererSettings_.showAxes = raster.showAxes;
    rendererSettings_.backgroundColor = glm::vec3(std::clamp(raster.backgroundColor.x, 0.0f, 1.0f),
                                                  std::clamp(raster.backgroundColor.y, 0.0f, 1.0f),
                                                  std::clamp(raster.backgroundColor.z, 0.0f, 1.0f));
    rendererSettings_.msaaSamples = raster.msaaSamples;
    // Wireframe, culling, normal mapping, debug overlays, clear color
    // and MSAA all change what is written into the HDR scene.
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::setGlassSettings(const EditorCommand& command) {
    const auto& glass = command.glass;
    const bool valid =
        glass.refractionScale >= 0.0f && glass.refractionScale <= 0.8f && glass.refractionSteps >= 4 &&
        glass.refractionSteps <= 32 && glass.volumeThicknessScale >= 0.0f && glass.volumeThicknessScale <= 4.0f &&
        glass.volumeGlassTransmission >= 0.0f && glass.volumeGlassTransmission <= 1.0f &&
        glass.volumeGlassRoughness >= 0.04f && glass.volumeGlassRoughness <= 1.0f &&
        glass.volumeGlassAttenuationDistance >= 0.05f && glass.volumeGlassAttenuationDistance <= 8.0f &&
        glass.dispersionStrength >= 0.0f && glass.dispersionStrength <= 2.5f && glass.glassDebugView >= 0 &&
        glass.glassDebugView <= 12 && std::isfinite(glass.volumeGlassAttenuationColor.x) &&
        std::isfinite(glass.volumeGlassAttenuationColor.y) && std::isfinite(glass.volumeGlassAttenuationColor.z);
    if (!valid) {
        statusMessage_ = "Inspector rejected invalid Glass settings.";
        return;
    }
    rendererSettings_.transmissionEnabled = glass.transmissionEnabled;
    rendererSettings_.dispersionEnabled = glass.dispersionEnabled;
    rendererSettings_.geometricThicknessEnabled = glass.geometricThicknessEnabled;
    rendererSettings_.twoInterfaceRefractionEnabled = glass.twoInterfaceRefractionEnabled;
    rendererSettings_.refractionScale = glass.refractionScale;
    rendererSettings_.refractionSteps = glass.refractionSteps;
    rendererSettings_.volumeThicknessScale = glass.volumeThicknessScale;
    rendererSettings_.volumeGlassOverrideEnabled = glass.volumeGlassOverrideEnabled;
    rendererSettings_.volumeGlassTransmission = glass.volumeGlassTransmission;
    rendererSettings_.volumeGlassRoughness = glass.volumeGlassRoughness;
    rendererSettings_.volumeGlassAttenuationColor =
        glm::vec3(std::clamp(glass.volumeGlassAttenuationColor.x, 0.0f, 1.0f),
                  std::clamp(glass.volumeGlassAttenuationColor.y, 0.0f, 1.0f),
                  std::clamp(glass.volumeGlassAttenuationColor.z, 0.0f, 1.0f));
    rendererSettings_.volumeGlassAttenuationDistance = glass.volumeGlassAttenuationDistance;
    rendererSettings_.dispersionStrength = glass.dispersionStrength;
    rendererSettings_.glassDebugView = static_cast<GlassDebugView>(glass.glassDebugView);
    if (renderer_ != nullptr) renderer_->invalidateTemporalHistory();
}

void Application::frameCamera(EditorCameraFrameTarget target) {
    switch (target) {
        case EditorCameraFrameTarget::Default:
            camera_.reset();
            break;
        case EditorCameraFrameTarget::Selection: {
            const SceneEntity* selected = scene_.find(selectedSceneEntity_);
            camera_.reset(selected ? glm::vec3(selected->worldTransform[3]) : modelPosition_);
            break;
        }
        case EditorCameraFrameTarget::Model:
            camera_.reset(modelPosition_);
            break;
    }
    cpuPreviewRestartRequested_ = true;
    if (renderer_) renderer_->invalidateTemporalHistory();
}
