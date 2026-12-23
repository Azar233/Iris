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
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "render/Shader.h"
#include <iomanip>

void Application::drawInspectorPanel() {
    if (std::getenv("IRIS_SHADER_PARAMETER_NARROW_PANEL")) {
        ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(1180, 60), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(260, 800), ImGuiCond_Always);
    }
    ImGui::SetNextWindowSizeConstraints(EditorUi::minimumDockedPanelSize, ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin(EditorUi::label("Inspector###Inspector"))) {
        renderer_->clearBufferPreviews();
        ImGui::End();
        return;
    }

    if (ImGui::BeginTabBar("InspectorTabs")) {
        const bool showObject = focusObjectTab_;
        focusObjectTab_ = false;
        if (ImGui::BeginTabItem(EditorUi::label("Object"), nullptr,
                                showObject ? ImGuiTabItemFlags_SetSelected : 0)) {
            drawObjectSettings();
            ImGui::EndTabItem();
        }

        const bool showRenderer = focusRendererTab_;
        focusRendererTab_ = false;
        if (ImGui::BeginTabItem(EditorUi::label("Renderer"), nullptr,
                                showRenderer ? ImGuiTabItemFlags_SetSelected : 0)) {
            drawRendererSettings();
            ImGui::EndTabItem();
        }
        const bool showBuffers = focusBuffersTab_;
        focusBuffersTab_ = false;
        if (ImGui::BeginTabItem(EditorUi::chinese ? "缓冲###Buffers" : "Buffers###Buffers", nullptr,
                                showBuffers ? ImGuiTabItemFlags_SetSelected : 0)) {
            drawBufferPreviewPanel();
            ImGui::EndTabItem();
        } else if (pendingBufferExportDirectory_.empty()) {
            renderer_->clearBufferPreviews();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void Application::drawObjectSettings() {
    SceneEntity* selectedEntity = scene_.find(selectedSceneEntity_);
    if (selectedEntity) {
        ImGui::TextWrapped("%s", EditorUi::entityName(selectedEntity->name));
        ImGui::TextDisabled(selectedEntity->light ? "Light entity #%llu" : "Render entity #%llu",
                            static_cast<unsigned long long>(selectedEntity->id));
    }
    if (EditorUi::section("Transform", true)) {
        if (!selectedEntity) {
            ImGui::TextWrapped("%s",
                               EditorUi::chinese
                                   ? "左键点击场景中的模型或在层级中选择对象。"
                                   : "Left-click a model in the viewport or select an object in the hierarchy.");
        } else {
            SceneTransform editedTransform = selectedEntity->transform;
            bool edited = EditorUi::DragFloat3(EditorUi::label("Position"), &editedTransform.translation.x, 0.01f);
            edited |= EditorUi::DragFloat3(EditorUi::label("Rotation"), &editedTransform.rotationDegrees.x, 0.25f);
            if (!selectedEntity->light && !selectedEntity->rigidBody)
                edited |=
                    EditorUi::DragFloat3(EditorUi::label("Scale"), &editedTransform.scale.x, 0.01f, 0.01f, 100.0f);
            if (ImGui::Button(EditorUi::label("Reset transform"), ImVec2(-1.0f, 0.0f))) {
                editedTransform.translation = glm::vec3(0.0f);
                editedTransform.rotationDegrees = glm::vec3(0.0f);
                editedTransform.scale = glm::vec3(1.0f);
                edited = true;
            }
            if (edited) requestTransform(selectedEntity->id, editedTransform);
        }
    }

    if (selectedEntity && selectedEntity->light && EditorUi::section("Light", true)) {
        auto light = *selectedEntity->light;
        const char* types[]{"Point", "Spot"};
        int type = static_cast<int>(light.type);
        bool changed = EditorUi::Combo("Light type", &type, types, 2);
        light.type = static_cast<LocalLightType>(type);
        changed |= EditorUi::ColorEdit3("Light color", &light.color.x);
        changed |= EditorUi::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 10000.0f);
        changed |= EditorUi::DragFloat("Range", &light.range, 0.05f, 0.05f, 1000.0f);
        if (light.type == LocalLightType::Spot)
            changed |= EditorUi::SliderFloat("Outer half-angle", &light.outerAngleDegrees, 1.0f, 89.0f, "%.1f deg");
        bool enabled = selectedEntity->visible;
        if (EditorUi::Checkbox("Light enabled", &enabled))
            editorSession_.request(
                EditorCommand{EditorCommandType::SetEntityVisibility, selectedEntity->id, 0U, enabled});
        if (changed) {
            EditorCommand command{EditorCommandType::SetLightEntitySettings, selectedEntity->id};
            command.light = EditorDomain::captureLightEntitySettings(light);
            editorSession_.request(std::move(command));
        }
    }
    if (selectedEntity && selectedEntity->model && EditorUi::section("Material", true)) {
        glm::vec3 editedTint = selectedEntity->tint;
        if (EditorUi::ColorEdit3(EditorUi::label("Entity tint"), &editedTint.x)) {
            EditorCommand command{EditorCommandType::SetEntityTint, selectedEntity->id};
            command.color = {editedTint.x, editedTint.y, editedTint.z};
            editorSession_.request(std::move(command));
        }
        const GpuModel* asset = gpuModelFor(selectedEntity->model.get());
        if (asset) {
            ImGui::Text("Meshes: %zu | Triangles: %zu", asset->meshCount(), asset->triangleCount());
            ImGui::Text("Materials: %zu | Textures: %zu", asset->materialCount(), asset->textureCount());
        }
        if (!selectedEntity->modelResource.empty()) {
            ImGui::TextDisabled("%s", selectedEntity->modelResource.c_str());
        }
    }

    if (selectedEntity && !selectedEntity->light && EditorUi::section("Lighting", true)) {
        bool visible = selectedEntity->visible;
        if (EditorUi::Checkbox(EditorUi::label("Visibility"), &visible)) {
            editorSession_.request(
                EditorCommand{EditorCommandType::SetEntityVisibility, selectedEntity->id, 0U, visible});
        }
        bool castsShadow = selectedEntity->castsShadow;
        if (EditorUi::Checkbox(EditorUi::label("Casts shadow"), &castsShadow)) {
            editorSession_.request(
                EditorCommand{EditorCommandType::SetEntityCastsShadow, selectedEntity->id, 0U, castsShadow});
        }
    }

    if (selectedEntity && EditorUi::section("Object actions")) {
        if (ImGui::Button(EditorUi::label("Delete"), ImVec2(-1.0f, 0.0f))) {
            editorSession_.request(EditorCommand{EditorCommandType::DeleteEntity, selectedEntity->id});
        }
    }
}

void Application::drawRendererSettings() {
    if (editorSession_.backend() == EditorRenderBackend::GpuPathTraced) {
        if (EditorUi::section("GPU Path Traced", true)) {
            bool changed = ImGui::InputInt("SPP", &rendererSettings_.gpuPathTracingSpp);
            changed |= ImGui::InputInt("Depth", &rendererSettings_.gpuPathTracingDepth);
            changed |= ImGui::InputInt("Seed", &rendererSettings_.gpuPathTracingSeed);
            rendererSettings_.gpuPathTracingSpp = std::clamp(rendererSettings_.gpuPathTracingSpp, 1, 65536);
            rendererSettings_.gpuPathTracingDepth = std::clamp(rendererSettings_.gpuPathTracingDepth, 1, 16);
            rendererSettings_.gpuPathTracingSeed = std::max(rendererSettings_.gpuPathTracingSeed, 0);
            changed |= ImGui::Button(EditorUi::chinese ? "重新采样" : "Restart sampling");
            if (std::getenv("IRIS_GPU_PT_UI_TEST") && ImGui::GetFrameCount() >= 22) {
                static int phase = 0;
                auto& io = ImGui::GetIO();
                if (phase == 0) {
                    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                    io.AddFocusEvent(true);
                    io.AddMousePosEvent((a.x + b.x) * .5f, (a.y + b.y) * .5f);
                    io.AddMouseButtonEvent(0, true);
                    ++phase;
                } else if (phase == 1) {
                    io.AddMouseButtonEvent(0, false);
                    ++phase;
                }
                if (changed) std::cout << "GPU PT actual Restart sampling button PASS\n";
            }
            if (changed) renderer_->invalidateTemporalHistory();
            const bool spatialChanged = EditorUi::propertyRow(
                EditorUi::chinese ? "空间降噪 (A-Trous)" : "Spatial denoise (A-Trous)", [&](const char* id) {
                    const bool value = ImGui::Checkbox(id, &rendererSettings_.gpuSpatialDenoise);
                    if (std::getenv("IRIS_GPU_PT_SPATIAL_UI_TEST")) {
                        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                        spatialInput_.button = {(a.x + b.x) * .5f, (a.y + b.y) * .5f};
                    }
                    return value;
                });
            if (std::getenv("IRIS_GPU_PT_SPATIAL_UI_TEST")) {
                auto& input = spatialInput_;
                if (spatialChanged) {
                    if (input.phase != 1 && input.phase != 3 && input.phase != 5)
                        throw std::runtime_error("Unexpected spatial UI input");
                    const bool expected = input.phase != 3;
                    if (rendererSettings_.gpuSpatialDenoise != expected)
                        throw std::runtime_error("Spatial checkbox selected wrong view");
                    ++input.phase;
                    std::cout << "GPU PT actual Spatial checkbox enabled=" << expected << " PASS" << std::endl;
                }
            }
            const bool temporalChanged = EditorUi::propertyRow(
                EditorUi::chinese ? "时间重投影" : "Temporal reprojection", [&](const char* id) {
                    const bool changed = ImGui::Checkbox(id, &rendererSettings_.gpuTemporalDenoise);
                    if (std::getenv("IRIS_GPU_PT_TEMPORAL_UI_TEST")) {
                        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                        spatialInput_.button = {(a.x + b.x) * .5f, (a.y + b.y) * .5f};
                    }
                    return changed;
                });
            if (std::getenv("IRIS_GPU_PT_TEMPORAL_UI_TEST") && temporalChanged) {
                auto& input = spatialInput_;
                if (input.phase != 1 && input.phase != 3 && input.phase != 5)
                    throw std::runtime_error("Unexpected temporal UI input");
                if (rendererSettings_.gpuTemporalDenoise != (input.phase != 3))
                    throw std::runtime_error("Temporal checkbox selected wrong view");
                ++input.phase;
                std::cout << "GPU PT temporal checkbox phase " << input.phase << " PASS\n";
            }
            const char* view = rendererSettings_.gpuTemporalDenoise
                                   ? (rendererSettings_.gpuSpatialDenoise ? "Denoised" : "Accumulated")
                                   : (rendererSettings_.gpuSpatialDenoise ? "Spatial" : "Raw");
            ImGui::TextDisabled("View: %s | transmission: Raw", view);
            if (rendererSettings_.gpuTemporalDenoise) {
                const auto& stats = renderer_->vulkanStatistics();
                ImGui::Text("Temporal GPU %.2f ms | Accept %u", stats.temporalGpuMilliseconds,
                            stats.temporalAccepted);
            }
            if (rendererSettings_.gpuSpatialDenoise) {
                const auto& stats = renderer_->vulkanStatistics();
                ImGui::Text("Spatial GPU %.2f ms | Guide %.2f ms", stats.spatialGpuMilliseconds,
                            stats.guideGpuMilliseconds);
            }
            ImGui::TextWrapped(
                EditorUi::chinese
                    ? "支持 PBR 纹理、折射与单一吸收介质；预览最长边 1280，实际尺寸受 Viewport "
                      "和设备容量限制。可通过 IrisBatch 导出 Raw/AOV。"
                    : "PBR textures, dielectric refraction and single absorbing medium; preview longest edge 1280, "
                      "subject to viewport size and device capacity. GPU jobs export Raw/AOVs through IrisBatch.");
        }
    }
    if (editorSession_.backend() == EditorRenderBackend::VulkanRaster) {
        const bool interaction = std::getenv("IRIS_VULKAN_RAY_QUERY_UI_TEST") != nullptr;
        if (interaction) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        if (EditorUi::section("Vulkan Ray Query", true)) {
            static int phase = 0;
            const auto click = [&](int target) {
                if (!interaction || ImGui::GetFrameCount() < 8 + target * 2) return;
                auto& io = ImGui::GetIO();
                if (phase == target) {
                    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                    io.AddFocusEvent(true);
                    io.AddMousePosEvent((a.x + b.x) * .5f, (a.y + b.y) * .5f);
                    io.AddMouseButtonEvent(0, true);
                    ++phase;
                } else if (phase == target + 1) {
                    io.AddMouseButtonEvent(0, false);
                    ++phase;
                }
            };
            bool changed = EditorUi::Checkbox(EditorUi::chinese ? "方向光阴影" : "Sun shadows",
                                              &rendererSettings_.vulkanRayQueryShadows);
            click(0);
            click(2);
            ImGui::BeginDisabled(!rendererSettings_.vulkanRayQueryShadows);
            changed |= EditorUi::Checkbox(EditorUi::chinese ? "阴影可见性调试" : "Shadow visibility debug",
                                          &rendererSettings_.vulkanShadowDebug);
            if (rendererSettings_.vulkanRayQueryShadows) click(4);
            ImGui::EndDisabled();
            if (changed) {
                renderer_->invalidateTemporalHistory();
                if (interaction)
                    std::cout << "Ray Query shadows UI: enabled=" << rendererSettings_.vulkanRayQueryShadows
                              << " debug=" << rendererSettings_.vulkanShadowDebug << '\n';
            }
            if (!renderer_->vulkanStatistics().rayQueryAvailable)
                ImGui::TextWrapped("Ray Query unavailable. Disable shadows or select Raster (CSM).");
        }
    }

    if (renderer_->shaderReloadFailed()) {
        if (ImGui::Button(EditorUi::chinese ? "重试 Shader 重载" : "Retry Shader reload"))
            editorSession_.request(EditorCommand{EditorCommandType::RetryShaderReload});
        if (std::getenv("MYRENDERER_SHADER_TRANSACTION_UI_RETRY") && shaderRetryInteractionPhase_ < 4) {
            auto& io = ImGui::GetIO();
            if (shaderRetryInteractionPhase_ < 2 || ImGui::IsWindowAppearing()) {
                ++shaderRetryInteractionPhase_;
            } else if (shaderRetryInteractionPhase_ == 2) {
                const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                io.AddFocusEvent(true);
                io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                io.AddMouseButtonEvent(0, true);
                ++shaderRetryInteractionPhase_;
            } else {
                io.AddMouseButtonEvent(0, false);
                ++shaderRetryInteractionPhase_;
            }
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.36f, 0.30f, 1.0f));
        ImGui::TextWrapped("%s", renderer_->shaderReloadStatus().c_str());
        ImGui::PopStyleColor();
    }

    if (EditorUi::section("Viewport", true)) {
        EditorUi::ColorEdit3(EditorUi::label("Background"), &rendererSettings_.backgroundColor.x);
        EditorUi::Checkbox(EditorUi::label("Ground grid"), &rendererSettings_.showGrid);
        EditorUi::Checkbox(EditorUi::label("Compass"), &rendererSettings_.showAxes);
        EditorUi::Checkbox(EditorUi::label("Wireframe"), &rendererSettings_.wireframe);
        EditorUi::Checkbox(EditorUi::label("Skybox"), &rendererSettings_.skyboxEnabled);
        if (editorSession_.backend() == EditorRenderBackend::Raster)
            EditorUi::Checkbox(EditorUi::label("Shadow mapping"), &rendererSettings_.shadowsEnabled);
    }
    if (EditorUi::section("Camera", true)) {
        auto cameraSettings = EditorDomain::captureCameraSettings(camera_);
        bool cameraChanged = EditorUi::SliderFloat(EditorUi::label("Field of view"),
                                                   &cameraSettings.fieldOfViewDegrees, 15.0f, 90.0f, "%.0f deg");
        cameraChanged |= EditorUi::SliderFloat(EditorUi::label("Far clip distance"), &cameraSettings.farPlane,
                                               100.0f, 2000.0f, "%.0f");
        if (cameraChanged) {
            EditorCommand command{EditorCommandType::SetCameraSettings};
            command.camera = cameraSettings;
            editorSession_.request(std::move(command));
        }
        if (ImGui::Button(EditorUi::label("Frame model"), ImVec2(-1.0f, 0.0f))) {
            frameCamera(EditorCameraFrameTarget::Model);
        }
    }
    if (expandAdvancedSettings_) {
        ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        expandAdvancedSettings_ = false;
    }
    if (ImGui::TreeNodeEx(EditorUi::label("Advanced render settings"), ImGuiTreeNodeFlags_SpanAvailWidth)) {
        if (ImGui::TreeNodeEx(EditorUi::label("Renderer core"), ImGuiTreeNodeFlags_SpanAvailWidth)) {
            drawAdvancedRendererSettings();
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }
}

void Application::drawAdvancedRendererSettings() {
    if (EditorUi::section("Stage")) {
        EditorUi::Checkbox(EditorUi::label("Ground receiver"), &showGroundPlane_);
        EditorUi::ColorEdit3(EditorUi::label("Ground color"), &groundColor_.x);
        EditorUi::DragFloat(EditorUi::label("Ground offset"), &groundOffset_, 0.01f, -3.0f, 0.0f, "%.2f");
        EditorUi::Checkbox(EditorUi::label("Comparison object"), &showComparisonObject_);
    }

    if (EditorUi::section("Material")) {
        EditorUi::ColorEdit3(EditorUi::label("Base color tint"), &rendererSettings_.baseColor.x);
        EditorUi::SliderFloat("Ambient", &rendererSettings_.ambientStrength, 0.0f, 1.0f);
        EditorUi::SliderFloat("Diffuse", &rendererSettings_.diffuseStrength, 0.0f, 2.0f);
        EditorUi::SliderFloat("Specular", &rendererSettings_.specularStrength, 0.0f, 2.0f);
        EditorUi::SliderFloat("Shininess", &rendererSettings_.shininess, 1.0f, 256.0f, "%.0f",
                              ImGuiSliderFlags_Logarithmic);
    }

    if (EditorUi::section("Shader development")) {
        EditorUi::Checkbox(EditorUi::label("Shader hot reload"), &rendererSettings_.shaderHotReloadEnabled);
        if (!renderer_->shaderReloadFailed() && !renderer_->shaderReloadStatus().empty())
            ImGui::TextDisabled("%s", renderer_->shaderReloadStatus().c_str());
    }
    if (EditorUi::section("GPU skinning & animation")) {
        const bool hasSkinning = model_ != nullptr && model_->hasSkinning();
        ImGui::BeginDisabled(!hasSkinning);
        EditorUi::Checkbox(EditorUi::label("Enable animation"), &animationEnabled_);
        EditorUi::Checkbox(EditorUi::label("Play"), &animationPlaying_);
        if (hasSkinning && model_->animationCount() > 0U) {
            animationClipIndex_ = std::min(animationClipIndex_, model_->animationCount() - 1U);
            if (ImGui::BeginCombo("Animation clip", model_->animationName(animationClipIndex_).c_str())) {
                for (std::size_t clip = 0; clip < model_->animationCount(); ++clip) {
                    const bool selected = clip == animationClipIndex_;
                    if (ImGui::Selectable(model_->animationName(clip).c_str(), selected)) {
                        animationClipIndex_ = clip;
                        animationTimeSeconds_ = 0.0f;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            const float duration = model_->animationDuration(animationClipIndex_);
            EditorUi::SliderFloat("Animation time", &animationTimeSeconds_, 0.0f, std::max(duration, 0.01f),
                                  "%.3f s");
            EditorUi::SliderFloat("Playback speed", &animationSpeed_, 0.0f, 3.0f, "%.2fx");
        }
        const char* skinDebugViews[] = {"Final", "Joint influence", "Dominant weight"};
        EditorUi::Combo("Skinning debug", &rendererSettings_.skinningDebugView, skinDebugViews, 3);
        if (hasSkinning) {
            ImGui::TextDisabled("%zu palette joints | %zu animation clip(s)", model_->jointCount(),
                                model_->animationCount());
        } else {
            ImGui::TextDisabled("Current asset has no skin palette");
        }
        ImGui::EndDisabled();
    }
    if (EditorUi::section("Render pipeline")) {
        int renderPath = static_cast<int>(rendererSettings_.renderPath);
        const char* renderPaths[] = {"Forward", "Deferred (hybrid)"};
        if (EditorUi::Combo("Opaque render path", &renderPath, renderPaths, 2)) {
            if (scene_.hasShaderMaterials() && renderPath != static_cast<int>(RenderPath::Forward))
                statusMessage_ = "ShaderMaterial requires Forward";
            else
                rendererSettings_.renderPath = static_cast<RenderPath>(renderPath);
        }
        ImGui::BeginDisabled(rendererSettings_.renderPath != RenderPath::Deferred);
        int gBufferDebug = static_cast<int>(rendererSettings_.gBufferDebugView);
        const char* gBufferDebugViews[] = {"Final lighting",       "Albedo", "Encoded normal",
                                           "Metallic / Roughness", "Depth",  "SSAO"};
        if (EditorUi::Combo("G-buffer debug", &gBufferDebug, gBufferDebugViews, 6)) {
            rendererSettings_.gBufferDebugView = static_cast<GBufferDebugView>(gBufferDebug);
        }
        ImGui::EndDisabled();
    }
    if (EditorUi::section("Local light stress")) {
        bool stressEnabled = lightStressDemoEnabled_;
        if (EditorUi::Checkbox("Enable stress scene", &stressEnabled)) {
            lightStressDemoEnabled_ = stressEnabled;
            if (lightStressDemoEnabled_) {
                activateLightStressPreset(false);
            } else {
                rendererSettings_.localLights.clear();
                statusMessage_ = "Local light stress scene disabled";
            }
        }
        ImGui::BeginDisabled(!lightStressDemoEnabled_);
        const char* lightTiers[] = {"Low (8)", "Medium (32)", "High (64)"};
        if (EditorUi::Combo("Local light tier", &localLightTierIndex_, lightTiers, 3)) {
            rebuildLocalLights();
        }
        const std::size_t spotCount =
            std::count_if(rendererSettings_.localLights.begin(), rendererSettings_.localLights.end(),
                          [](const LocalLight& light) { return light.type == LocalLightType::Spot; });
        ImGui::TextDisabled("%zu point + %zu spot | 100 objects", rendererSettings_.localLights.size() - spotCount,
                            spotCount);
        ImGui::EndDisabled();
    }
    if (EditorUi::section("Raster visibility")) {
        EditorUi::Checkbox("CPU frustum culling", &rendererSettings_.frustumCullingEnabled);
        const auto& visibility = renderer_->rasterVisibility();
        ImGui::TextDisabled("Submesh draws %llu / %llu | culled %llu",
                            static_cast<unsigned long long>(visibility.submittedDraws - visibility.culledDraws),
                            static_cast<unsigned long long>(visibility.submittedDraws),
                            static_cast<unsigned long long>(visibility.culledDraws));
        ImGui::TextDisabled("Static depth shadows: %s",
                            renderer_->shadowDepthReused() ? "reused" : "rendered / inactive");
    }
    if (EditorUi::section("Instance submission stress")) {
        bool instanceStressEnabled = instanceStressDemoEnabled_;
        if (EditorUi::Checkbox("Enable 2,500-instance scene", &instanceStressEnabled)) {
            instanceStressDemoEnabled_ = instanceStressEnabled;
            if (instanceStressDemoEnabled_) {
                activateInstanceStressPreset(true);
            } else {
                rendererSettings_.instanceOptimizationEnabled = false;
                statusMessage_ = "Instance stress scene disabled";
            }
        }
        ImGui::BeginDisabled(!instanceStressDemoEnabled_);
        EditorUi::Checkbox("GPU instancing / batching", &rendererSettings_.instanceOptimizationEnabled);
        ImGui::BeginDisabled(!rendererSettings_.instanceOptimizationEnabled);
        EditorUi::Checkbox("Projected-size LOD", &rendererSettings_.lodSelectionEnabled);
        ImGui::EndDisabled();
        const auto& lodCounts = renderer_->lodInstanceCounts();
        ImGui::TextDisabled("Submitted %zu | visible %zu | culled %zu", renderer_->submittedInstanceCount(),
                            renderer_->visibleInstanceCount(), renderer_->culledInstanceCount());
        ImGui::TextDisabled("LOD0 / 1 / 2: %zu / %zu / %zu | prep %.3f ms", lodCounts[0], lodCounts[1],
                            lodCounts[2], renderer_->instancePreparationMilliseconds());
        ImGui::TextDisabled("Submitted triangles: %zu", renderer_->renderedInstanceTriangleCount());
        ImGui::EndDisabled();
    }
    if (EditorUi::section("Lighting & environment")) {
        if (editorSession_.backend() == EditorRenderBackend::Raster)
            EditorUi::Checkbox("Metallic-roughness PBR", &rendererSettings_.pbrEnabled);
        EditorUi::Checkbox("Image-based lighting", &rendererSettings_.iblEnabled);
        {
            auto cascades = EditorDomain::capturePbrEnvironmentSettings(rendererSettings_);
            const char* skyEnvironments[] = {EditorUi::chinese ? "局部多云" : "Partly cloudy",
                                             EditorUi::chinese ? "阴天" : "Overcast",
                                             EditorUi::chinese ? "晴天" : "Clear sky"};
            bool changed = EditorUi::Combo(EditorUi::label("Sky environment"), &cascades.environmentPreset,
                                           skyEnvironments, 3);
            EditorUi::tooltip("Sky environment");
            changed |= EditorUi::SliderInt(EditorUi::label("Shadow cascades"), &cascades.shadowCascadeCount, 1, 4);
            changed |= EditorUi::SliderFloat(EditorUi::label("Cascade split blend"),
                                             &cascades.shadowCascadeSplitLambda, 0.0f, 1.0f, "%.2f");
            changed |=
                EditorUi::Checkbox(EditorUi::label("Show cascade regions"), &cascades.shadowCascadeDebugView);
            if (changed) {
                EditorCommand command{EditorCommandType::SetPbrEnvironmentSettings};
                command.pbrEnvironment = cascades;
                editorSession_.request(std::move(command));
            }
        }
        EditorUi::Checkbox("Colored transmission shadows", &rendererSettings_.coloredTransmissionShadowsEnabled);
    }
    if (EditorUi::section("Glass feature toggles")) {
        EditorUi::Checkbox("Glass transmission", &rendererSettings_.transmissionEnabled);
        EditorUi::Checkbox("Dispersion", &rendererSettings_.dispersionEnabled);
        EditorUi::Checkbox("Geometric glass thickness", &rendererSettings_.geometricThicknessEnabled);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Uses a back-face depth pass for closed glass meshes; "
                              "falls back to the material thickness/texture when no exit surface is found.");
        }
        EditorUi::Checkbox("Two-interface refraction", &rendererSettings_.twoInterfaceRefractionEnabled);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Traces the curved exit surface and applies Snell refraction again "
                              "when light leaves the glass.");
        }
        EditorUi::SliderFloat("Refraction scale", &rendererSettings_.refractionScale, 0.0f, 0.8f, "%.3f");
        EditorUi::SliderInt("Refraction steps", &rendererSettings_.refractionSteps, 4, 32);
        EditorUi::SliderFloat("Volume thickness scale", &rendererSettings_.volumeThicknessScale, 0.0f, 4.0f,
                              "%.2f");
        EditorUi::Checkbox("Volume glass material override", &rendererSettings_.volumeGlassOverrideEnabled);
        if (rendererSettings_.volumeGlassOverrideEnabled) {
            int presetIndex = static_cast<int>(volumeGlassPreset_);
            const char* presetNames[] = {"Clear", "Olive", "Amber", "Crystal"};
            if (EditorUi::Combo("Glass preset", &presetIndex, presetNames, 4)) {
                applyVolumeGlassPreset(static_cast<VolumeGlassPreset>(presetIndex));
            }
            EditorUi::SliderFloat("Glass transmission", &rendererSettings_.volumeGlassTransmission, 0.0f, 1.0f,
                                  "%.2f");
            EditorUi::SliderFloat("Glass roughness", &rendererSettings_.volumeGlassRoughness, 0.04f, 1.0f, "%.2f");
            EditorUi::ColorEdit3("Attenuation color", &rendererSettings_.volumeGlassAttenuationColor.x);
            EditorUi::SliderFloat("Attenuation distance", &rendererSettings_.volumeGlassAttenuationDistance, 0.05f,
                                  8.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::Button("Clear")) {
                applyVolumeGlassPreset(VolumeGlassPreset::Clear);
            }
            ImGui::SameLine();
            if (ImGui::Button("Olive")) {
                applyVolumeGlassPreset(VolumeGlassPreset::Olive);
            }
            ImGui::SameLine();
            if (ImGui::Button("Amber")) {
                applyVolumeGlassPreset(VolumeGlassPreset::Amber);
            }
        }
        ImGui::BeginDisabled(!rendererSettings_.dispersionEnabled);
        EditorUi::SliderFloat("Dispersion override", &rendererSettings_.dispersionStrength, 0.0f, 2.5f, "%.2f");
        if (rendererSettings_.dispersionStrength > 0.0f) {
            ImGui::TextDisabled("Abbe number: %.2f", 20.0f / rendererSettings_.dispersionStrength);
        } else {
            ImGui::TextDisabled("Abbe number: material-driven");
        }
        ImGui::EndDisabled();
    }

    if (EditorUi::section("Render diagnostics")) {
        int glassDebugView = static_cast<int>(rendererSettings_.glassDebugView);
        const char* glassDebugViews[] = {"Final",
                                         "Reflection",
                                         "Refraction",
                                         "IOR",
                                         "Refracted UV",
                                         "Thickness",
                                         "Transmittance",
                                         "RGB dispersion",
                                         "Front/back thickness data",
                                         "Exit surface normal",
                                         "Object ID",
                                         "Caustics map",
                                         "Transmission shadow"};
        if (EditorUi::Combo("Glass debug view", &glassDebugView, glassDebugViews, 13)) {
            rendererSettings_.glassDebugView = static_cast<GlassDebugView>(glassDebugView);
        }
        EditorUi::SliderFloat("Environment", &rendererSettings_.environmentIntensity, 0.0f, 2.0f, "%.2f");
        ImGui::TextDisabled("Shadow map: %d x %d", renderer_->shadowResolution(), renderer_->shadowResolution());
    }

    if (EditorUi::section("Postprocessing")) {
        EditorUi::Checkbox("Tone mapping", &rendererSettings_.toneMapping);
        EditorUi::SliderFloat("Exposure", &rendererSettings_.exposure, 0.05f, 8.0f, "%.2f");
        EditorUi::Checkbox("Bloom", &rendererSettings_.bloom);
        if (rendererSettings_.bloom) {
            EditorUi::SliderFloat("Bloom threshold", &rendererSettings_.bloomThreshold, 0.0f, 8.0f, "%.2f");
            EditorUi::SliderFloat("Bloom intensity", &rendererSettings_.bloomIntensity, 0.0f, 2.0f, "%.2f");
        }
        EditorUi::Checkbox("Temporal AA", &rendererSettings_.temporalAaEnabled);
    }

    if (EditorUi::section("Ambient occlusion")) {
        ImGui::BeginDisabled(rendererSettings_.renderPath != RenderPath::Deferred);
        EditorUi::Checkbox("SSAO", &rendererSettings_.ssaoEnabled);
        ImGui::BeginDisabled(!rendererSettings_.ssaoEnabled);
        EditorUi::SliderFloat("SSAO radius", &rendererSettings_.ssaoRadius, 0.05f, 2.0f, "%.2f");
        EditorUi::SliderFloat("SSAO bias", &rendererSettings_.ssaoBias, 0.0f, 0.15f, "%.3f");
        EditorUi::SliderFloat("SSAO strength", &rendererSettings_.ssaoStrength, 0.1f, 3.0f, "%.2f");
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }

    if (EditorUi::section("Rasterization")) {
        EditorUi::Checkbox(EditorUi::label("Back-face culling"), &rendererSettings_.cullBackFaces);
        EditorUi::Checkbox(EditorUi::label("Normal mapping"), &rendererSettings_.normalMapping);
        const char* msaaOptions[] = {"1x", "4x"};
        int msaaSelection = rendererSettings_.msaaSamples > 1 ? 1 : 0;
        if (EditorUi::Combo("MSAA", &msaaSelection, msaaOptions, 2)) {
            rendererSettings_.msaaSamples = msaaSelection == 0 ? 1 : 4;
        }
        ImGui::TextDisabled("Active samples: %dx", renderer_->activeMsaaSamples());
    }

    if (EditorUi::section("Directional light")) {
        EditorUi::DragFloat3(EditorUi::label("Direction"), &rendererSettings_.lightDirection.x, 0.01f, -1.0f, 1.0f,
                             "%.2f");
    }

    if (EditorUi::section("Runtime")) {
        if (EditorUi::Checkbox("VSync", &vsync_)) {
            glfwSwapInterval(vsync_ ? 1 : 0);
        }
        ImGui::Text("CPU frame: %.2f ms", cpuFrameTimeMilliseconds_);
        if (renderer_->hasGpuFrameTime()) {
            ImGui::Text("GPU viewport: %.2f ms", renderer_->gpuFrameTimeMilliseconds());
        } else {
            ImGui::TextDisabled("GPU viewport: collecting...");
        }

        ImGui::Text("Draw calls: %zu", renderer_->drawCallCount());
        ImGui::Text("Estimated opaque traffic: %.1f MiB/frame",
                    static_cast<double>(renderer_->estimatedOpaqueTrafficBytesPerFrame()) / (1024.0 * 1024.0));
        ImGui::Text("Active passes: %zu", renderer_->activePassNames().size());
        for (std::size_t passIndex = 0; passIndex < renderer_->activePassNames().size(); ++passIndex) {
            const auto& passName = renderer_->activePassNames()[passIndex];
            const auto timing =
                std::find_if(renderer_->gpuPassTimings().begin(), renderer_->gpuPassTimings().end(),
                             [&](const GpuPassTiming& candidate) { return candidate.name == passName; });
            if (timing != renderer_->gpuPassTimings().end()) {
                ImGui::BulletText("%s: %.3f ms", passName.c_str(), timing->milliseconds);
            } else {
                ImGui::BulletText("%s: collecting...", passName.c_str());
            }
            if (passIndex < renderer_->activePassContexts().size() &&
                ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                const RenderPassContext& context = renderer_->activePassContexts()[passIndex];
                ImGui::BeginTooltip();
                ImGui::TextDisabled("Inputs");
                for (const std::string& input : context.inputs) ImGui::BulletText("%s", input.c_str());
                ImGui::TextDisabled("Outputs");
                for (const std::string& output : context.outputs) ImGui::BulletText("%s", output.c_str());
                ImGui::EndTooltip();
            }
        }
        ImGui::Text("Triangles: %zu", model_ ? loadedTriangleCount_ : 0U);
        ImGui::Text("Texture memory: %.2f MiB", static_cast<double>(loadedTextureMemoryBytes_) / (1024.0 * 1024.0));
        ImGui::Text("Render memory: %.2f MiB",
                    static_cast<double>(renderer_->estimatedRenderMemoryBytes()) / (1024.0 * 1024.0));
        if (lastLoadTotalMilliseconds_ > 0.0) {
            ImGui::TextDisabled("Last load: %.1f ms CPU + %.1f ms GPU = %.1f ms", lastCpuImportMilliseconds_,
                                lastGpuUploadMilliseconds_, lastLoadTotalMilliseconds_);
        }
        ImGui::TextWrapped("%s", gpuDescription_.c_str());
    }
}

void Application::drawBufferPreviewPanel() {
    const bool supported = editorSession_.backend() == EditorRenderBackend::Raster &&
                           rendererSettings_.renderPath == RenderPath::Deferred;
    if (!supported) {
        renderer_->clearBufferPreviews();
        ImGui::TextWrapped(EditorUi::chinese ? "G-buffer 仅在常规 Deferred 实时路径中可用。"
                                             : "G-buffer requires the standard Deferred real-time path.");
        if (editorSession_.backend() == EditorRenderBackend::Raster &&
            ImGui::Button(EditorUi::chinese ? "切换到 Deferred" : "Switch to Deferred")) {
            rendererSettings_.renderPath = RenderPath::Deferred;
            renderer_->invalidateTemporalHistory();
        }
        if (!pendingBufferExportDirectory_.empty()) {
            std::cerr << "Buffer export unavailable: requires standard Deferred rendering\n";
            pendingBufferExportDirectory_.clear();
        }
        return;
    }
    if (std::getenv("MYRENDERER_BUFFERS_COLLAPSED")) ImGui::SetNextItemOpen(false, ImGuiCond_Once);
    const bool gbufferOpen = ImGui::CollapsingHeader("G-buffer", ImGuiTreeNodeFlags_DefaultOpen);

    // Exercise the actual ImGui input path in the opt-in drawer acceptance run.
    if (std::getenv("MYRENDERER_BUFFER_DRAWER_INTERACTION") && !pendingModelImport_.has_value() &&
        !scene_.entities().empty()) {
        static int phase = 0;
        auto& io = ImGui::GetIO();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        if (phase == 0 || phase == 2) {
            if (phase == 2 && gbufferOpen)
                throw std::runtime_error("G-buffer drawer did not close after mouse input");
            io.AddFocusEvent(true);
            io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            io.AddMouseButtonEvent(0, true);
            ++phase;
        } else if (phase == 1 || phase == 3) {
            io.AddMouseButtonEvent(0, false);
            ++phase;
        } else if (phase == 4) {
            if (!gbufferOpen) throw std::runtime_error("G-buffer drawer did not reopen after mouse input");
            bufferDrawerInteractionComplete_ = true;
            std::cout << "Buffer drawer interaction: PASS (mouse close / reopen)\n";
            ++phase;
        }
    }
    const bool exportRequested = !pendingBufferExportDirectory_.empty();
    if (!gbufferOpen && !exportRequested && !rendererSettings_.ssaoEnabled) {
        renderer_->clearBufferPreviews();
    } else {
        const int w = exportRequested ? renderer_->renderWidth() : 384;
        const int h = exportRequested ? renderer_->renderHeight()
                                      : std::max(1, static_cast<int>(384.0f * renderer_->renderHeight() /
                                                                     std::max(renderer_->renderWidth(), 1)));
        renderer_->updateBufferPreviews(w, h);
    }
    const auto& textures = renderer_->bufferPreviewTextures();
    auto image = [&](int i, const char* title, const char* tip) {
        if (textures[static_cast<std::size_t>(i)] == 0U) return;
        ImGui::PushID(i);
        if (ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen)) {
            const float w = std::clamp(ImGui::GetContentRegionAvail().x, 1.0f, 160.0f);
            const float h = w * renderer_->renderHeight() / std::max(renderer_->renderWidth(), 1);
            ImGui::Image(static_cast<ImTextureID>(textures[static_cast<std::size_t>(i)]), ImVec2(w, h),
                         ImVec2(0, 1), ImVec2(1, 0));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        }
        ImGui::PopID();
    };
    if (gbufferOpen) {
        ImGui::BeginDisabled(textures[0] == 0U);
        if (ImGui::Button(EditorUi::chinese ? "导出通道 PNG" : "Export channel PNGs")) {
            const auto screenshot = nextScreenshotPath();
            pendingBufferExportDirectory_ = screenshot.parent_path() / ("buffers-" + screenshot.stem().string());
            bufferExportWarmup_ = 0;
        }
        ImGui::EndDisabled();
        image(0, "Albedo", "Linear base color, displayed without tone mapping.");
        image(1, "Normal", "World-space normal encoded into RGB [0, 1].");
        image(2, "Metallic / Roughness", "R: metallic, G: roughness, B: zero.");
        image(3, "Depth (contrast)", "Contrast visualization of device depth; not metric linear depth.");
        image(4, "Motion", "RG: signed UV motion x8 + 0.5; blue: valid history. Static pixels are black.");
    }
    if (ImGui::CollapsingHeader("SSAO", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (textures[5])
            image(5, "Occlusion", "White: unoccluded, black: ambient occlusion. Resolved SSAO buffer.");
        else
            ImGui::TextWrapped(EditorUi::chinese ? "SSAO 未启用。" : "SSAO is disabled.");
        ImGui::Checkbox("Enable SSAO", &rendererSettings_.ssaoEnabled);
    }
    if (exportRequested && !pendingModelImport_.has_value() && !scene_.entities().empty() && textures[0]) {
        if (bufferExportWarmup_ > 0)
            --bufferExportWarmup_;
        else {
            std::string error;
            const bool saved = renderer_->saveBufferPreviews(pendingBufferExportDirectory_, error);
            statusMessage_ = saved ? "Saved real GPU buffers: " + pendingBufferExportDirectory_.string()
                                   : "Buffer export failed: " + error;
            std::cout << statusMessage_ << '\n';
            pendingBufferExportDirectory_.clear();
        }
    }
}
