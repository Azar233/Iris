#include "app/EditorAutomation.h"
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
#include "app/FileDialog.h"
#include "pathtracer/SceneSnapshotCapture.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <fstream>
#include <iomanip>
#include "render/Shader.h"

namespace {
const char* activityName(EditorActivity activity) {
    switch (activity) {
        case EditorActivity::Edit:
            return "Edit";
        case EditorActivity::Preview:
            return "Preview";
        case EditorActivity::Bake:
            return "Bake";
        case EditorActivity::Render:
            return "Render";
    }
    return "Unknown";
}
} // namespace

void Application::drawViewportPanel(Automation& automation) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::Begin(EditorUi::label("Scene###Viewport"));
    ImGui::PopStyleVar();
    if (!visible) {
        ImGui::End();
        return;
    }

    ImGui::SetCursorPos(ImVec2(8.0f, 30.0f));
    const bool guideCutTest = std::getenv("IRIS_GPU_PT_GUIDE_CUT_TEST") != nullptr;
    auto& guideCutInput = guideCutInput_;
    int& guideCutPhase = guideCutInput.phase;
    if (guideCutTest && guideCutPhase == 0) {
        const auto* selected = scene_.find(selectedSceneEntity_);
        camera_.reset(selected ? glm::vec3(selected->worldTransform[3]) : modelPosition_);
        guideCutPhase = 1;
    }
    if (ImGui::SmallButton(EditorUi::label("Frame"))) {
        frameCamera(EditorCameraFrameTarget::Selection);
        if (guideCutTest && guideCutPhase == 4) {
            guideCutPhase = 5;
            std::cout << "GPU PT actual Frame camera-cut button activated" << std::endl;
        }
    }
    const ImVec2 frameButton((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * .5f,
                             (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * .5f);
    if (guideCutTest) {
        guideCutInput.button = {frameButton.x, frameButton.y};
        if (guideCutPhase == 3 && ImGui::IsItemHovered()) guideCutPhase = 4;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(142.0f);
    if (ImGui::SmallButton(viewportRenderMode_ == 0 ? EditorUi::label("Save PNG") : EditorUi::label("Export"))) {
        if (viewportRenderMode_ == 0)
            pendingScreenshotPath_ = nextScreenshotPath();
        else
            exportCpuPreview();
    }
    if (viewportRenderMode_ == 1) {
        ImGui::SameLine();
        if (ImGui::SmallButton(cpuPreviewPaused_ ? "Resume" : "Pause")) {
            editorSession_.requestPause(!cpuPreviewPaused_);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart"))
            editorSession_.request(EditorCommand{EditorCommandType::RestartCpuPreview});
        ImGui::SameLine();
        if (ImGui::SmallButton("CPU Settings") || std::getenv("MYRENDERER_EDITOR_CPU_SETTINGS"))
            ImGui::OpenPopup("CpuPreviewSettings");
        ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Appearing);
        if (ImGui::BeginPopup("CpuPreviewSettings")) {
            auto settings = cpuPreviewSettings();
            bool changed = false;
            const char* scaleNames[] = {"Auto (1/4 -> 1/2 -> Full)", "1/4", "1/2", "Full"};
            changed |= EditorUi::Combo("Preview resolution", &settings.scaleMode, scaleNames, 4);
            changed |= EditorUi::SliderInt("Target SPP", &settings.samplesPerPixel, 1, 4096, "%d",
                                           ImGuiSliderFlags_Logarithmic);
            changed |= EditorUi::SliderInt("Max depth", &settings.maxDepth, 1, 32);
            changed |=
                EditorUi::propertyRow("Seed", [&](const char* id) { return ImGui::InputInt(id, &settings.seed); });
            settings.seed = std::max(settings.seed, 0);
            const char* outputNames[] = {"Beauty", "Albedo",   "Normal",       "Depth",
                                         "Direct", "Indirect", "Sample Count", "Variance"};
            changed |= EditorUi::Combo("AOV", &settings.output, outputNames, 8);
            ImGui::SeparatorText("P0-D sampling / denoising");
            changed |= EditorUi::Checkbox("AOV A-Trous denoiser", &settings.denoise);
            ImGui::BeginDisabled(!settings.denoise);
            changed |= EditorUi::SliderInt("A-Trous passes", &settings.atrousIterations, 1, 6);
            changed |= EditorUi::Checkbox("Temporal reprojection", &settings.temporalDenoise);
            changed |= EditorUi::Checkbox("Firefly clamp (biased)", &settings.fireflyClamp);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Optional biased preview mode; never used for reference images.");
            ImGui::EndDisabled();
            changed |= EditorUi::Checkbox("Power-weighted lights", &settings.powerWeightedLights);
            changed |= EditorUi::Checkbox("GGX visible normals (VNDF)", &settings.ggxVndf);
            ImGui::TextDisabled("Camera/scene/light/settings changes cancel stale work.");
            if (changed) {
                EditorCommand command{EditorCommandType::SetCpuPreviewSettings};
                command.cpuPreview = settings;
                editorSession_.request(std::move(command));
            }
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(EditorUi::label("Panels"))) ImGui::OpenPopup("ViewportPanels");
    if (ImGui::BeginPopup("ViewportPanels")) {
        ImGui::MenuItem(EditorUi::label("Hierarchy###Hierarchy"), nullptr, &hierarchyPanelOpen_);
        ImGui::MenuItem(EditorUi::label("Inspector###Inspector"), nullptr, &inspectorPanelOpen_);
        ImGui::MenuItem(EditorUi::label("Project###Workspace"), nullptr, &assetsPanelOpen_);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    EditorUi::toolbarToggle("Grid", &rendererSettings_.showGrid);
    ImGui::SameLine();
    EditorUi::toolbarToggle("Ground", &showGroundPlane_);
    ImGui::SameLine();
    EditorUi::toolbarToggle("Compass", &rendererSettings_.showAxes);
    drawTransformTools();
    const char* viewportHelp = EditorUi::chinese ? "左键选择 | Delete 删除 | 右键旋转 | 中键平移"
                                                 : "LMB select | Delete remove | RMB orbit | MMB pan";
    const float helpStart = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
    const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (helpStart + ImGui::CalcTextSize(viewportHelp).x <= rightEdge) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", viewportHelp);
    } else if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", viewportHelp);
    }
    ImGui::SetCursorPosY(58.0f);

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const int width = renderWidthOverride_ > 0 ? renderWidthOverride_ : std::max(static_cast<int>(available.x), 1);
    const int height =
        renderHeightOverride_ > 0 ? renderHeightOverride_ : std::max(static_cast<int>(available.y), 1);

    const ImVec2 imageOrigin = ImGui::GetCursorScreenPos();
    auto renderItems = prepareRenderItems();
    if (!loadedSceneDocument_) {
        rendererSettings_.causticsReceiverPlaneY = modelPosition_.y + groundOffset_ * modelScale_ + 0.002f;
    }
    rendererSettings_.causticsAnimationPhase =
        rendererSettings_.causticsAnimated ? static_cast<float>(std::fmod(glfwGetTime() * 0.16, 1.0)) : 0.0f;
    rendererSettings_.water.timeSeconds = animationTimeSeconds_;
    automation.updateLightStream();
    Camera previewCamera = camera_;
    RendererSettings previewSettings = rendererSettings_;

    const auto entityLights = scene_.buildLocalLights();
    previewSettings.vulkanRaster = editorSession_.backend() == EditorRenderBackend::VulkanRaster;
    previewSettings.vulkanPathTraced = editorSession_.backend() == EditorRenderBackend::GpuPathTraced;
    previewSettings.localLights.insert(previewSettings.localLights.end(), entityLights.begin(), entityLights.end());
    automation.capturePresentation(previewCamera, previewSettings);
    if (lightStressDemoEnabled_ || instanceStressDemoEnabled_) {
        for (const RenderItem& item : buildRenderItems()) {
            if (std::find(stressEntities_.begin(), stressEntities_.end(), item.entityId) == stressEntities_.end() &&
                item.entityId != primaryEntity_ && item.entityId != comparisonEntity_ &&
                item.model != groundModel_.get() && item.model != glassBackdropModel_.get())
                renderItems.push_back(item);
        }
    }
    const bool cpuPreviewVisible = viewportRenderMode_ == 1 && !benchmarkMode_ && !referenceComparisonMode_;
    if (cpuPreviewVisible) {
        updateCpuPreview(width, height);
        if (!pendingCpuPreviewExportPath_.empty()) {
            const auto published = cpuPreviewTask_.progressSnapshot();
            if (published && published->taskId == cpuPreviewTaskId_ &&
                published->image.completedSamples >= static_cast<std::uint32_t>(cpuPreviewSamplesPerPixel_)) {
                pathtracer::writeRenderOutput(published->image, pathtracer::RenderOutput::Beauty,
                                              pendingCpuPreviewExportPath_, {pathtracer::RenderFileFormat::Png});
                std::cout << "CPU preview reference exported: " << pendingCpuPreviewExportPath_ << '\n';

                pendingCpuPreviewExportPath_.clear();
                glfwSetWindowShouldClose(window_, GLFW_TRUE);
            }
        }
    } else {
        renderer_->setTemporalFrame(editorSession_.frame(), editorSession_.framesPerSecond());
        try {
            renderer_->render(renderItems, previewCamera, previewSettings, width, height);
        } catch (const std::exception& error) {
            if (!previewSettings.vulkanRaster && !previewSettings.vulkanPathTraced) throw;
            if (std::getenv("IRIS_VULKAN_RASTER") || std::getenv("IRIS_VULKAN_PATH_TRACER")) throw;
            statusMessage_ = error.what();
        }
        automation.checkLightStream();
        if (previewSettings.vulkanPathTraced) checkGpuPreview(previewSettings);
    }
    if (referenceComparisonMode_ && !referenceComparisonComplete_ && !pendingModelImport_.has_value() &&
        !scene_.entities().empty()) {
        if (referenceComparisonWarmupFrames_ > 0) {
            --referenceComparisonWarmupFrames_;
        } else {
            captureReferenceComparison(width, height);
        }
    }
    if (!cpuPreviewVisible && !benchmarkMode_ && !referenceComparisonMode_ && !hideSelectionOutlineForAutomation_ &&
        !previewSettings.vulkanRaster && !previewSettings.vulkanPathTraced) {
        renderer_->drawSelectionOutline(renderItems, previewCamera, selectedSceneEntity_,
                                        previewSettings.cullBackFaces);
    }

    const auto gpuScreenshotSamples = renderer_->gpuPathTracedSamples();
    const bool gpuScreenshotReady =
        !previewSettings.vulkanPathTraced ||
        (gpuScreenshotSamples &&
         *gpuScreenshotSamples >=
             (std::getenv("IRIS_GPU_PT_EXPORT") ? static_cast<unsigned>(previewSettings.gpuPathTracingSpp) : 1U));
    if (!cpuPreviewVisible && gpuScreenshotReady && !pendingScreenshotPath_.empty() &&
        (!scene_.entities().empty() || loadedSceneDocument_) && !pendingModelImport_.has_value() &&
        pendingScreenshotWarmupFrames_ > 0) {
        --pendingScreenshotWarmupFrames_;
    } else if (!cpuPreviewVisible && gpuScreenshotReady && !pendingScreenshotPath_.empty() &&
               (!scene_.entities().empty() || loadedSceneDocument_) && !pendingModelImport_.has_value()) {
        std::string screenshotError;
        if (renderer_->saveScreenshot(pendingScreenshotPath_, screenshotError)) {
            statusMessage_ = "Saved screenshot (MSAA " + std::to_string(renderer_->activeMsaaSamples()) +
                             "x): " + pendingScreenshotPath_.string();
            std::cout << statusMessage_ << '\n';
        } else {
            statusMessage_ = "Screenshot failed: " + screenshotError;
            std::cerr << statusMessage_ << '\n';
        }
        pendingScreenshotPath_.clear();
    }

    const bool hasCurrentCpuTexture = cpuPreviewVisible && cpuPreviewTexture_ != 0U && cpuPreviewTaskId_ != 0U &&
                                      cpuPreviewUploadedTaskId_ == cpuPreviewTaskId_;
    if (cpuPreviewVisible && !hasCurrentCpuTexture) {
        ImGui::InvisibleButton("###CpuPreviewWaiting",
                               ImVec2(static_cast<float>(width), static_cast<float>(height)));
        ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                  IM_COL32(18, 21, 28, 255));
    } else {
        const unsigned int viewportTexture = cpuPreviewVisible ? cpuPreviewTexture_ : renderer_->colorTexture();
        ImVec2 imageSize(static_cast<float>(width), static_cast<float>(height));
        if (previewSettings.vulkanPathTraced) {
            const float scale =
                std::min(std::max(available.x, 1.0f) / imageSize.x, std::max(available.y, 1.0f) / imageSize.y);
            imageSize.x *= scale;
            imageSize.y *= scale;
        }
        ImGui::Image(static_cast<ImTextureID>(static_cast<std::uintptr_t>(viewportTexture)), imageSize,
                     ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
    }

    if (cpuPreviewVisible) {
        const ImVec2 imageMin = ImGui::GetItemRectMin();
        const auto progress = cpuPreviewProgress_;
        const bool current = progress && progress->taskId == cpuPreviewTaskId_;
        const std::uint32_t completed = current ? progress->image.completedSamples : 0U;
        const pathtracer::RenderStatistics* statistics = current ? &progress->image.statistics : nullptr;
        const char* outputNames[] = {"Beauty", "Albedo",   "Normal",       "Depth",
                                     "Direct", "Indirect", "Sample Count", "Variance"};
        const char* state =
            cpuPreviewSingleFrameRefresh_ ? "Refreshing frame"
            : cpuPreviewPaused_
                ? "Paused"
                : (!current || cpuPreviewTaskId_ == 0U
                       ? "Restarting"
                       : (progress->status == pathtracer::RenderStatus::Completed
                              ? "Complete"
                              : (progress->status == pathtracer::RenderStatus::Failed ? "Failed" : "Rendering")));
        char overlay[640]{};
        const double denoiseMilliseconds = current ? progress->denoised.milliseconds : 0.0;
        const std::size_t historyAccepted = current ? progress->denoised.temporalAccepted : 0U;
        const std::size_t historyRejected = current ? progress->denoised.temporalRejected : 0U;
        const bool filteredOutput =
            cpuPreviewDenoise_ && (cpuPreviewOutput_ == static_cast<int>(pathtracer::RenderOutput::Beauty) ||
                                   cpuPreviewOutput_ == static_cast<int>(pathtracer::RenderOutput::Direct) ||
                                   cpuPreviewOutput_ == static_cast<int>(pathtracer::RenderOutput::Indirect));
        std::snprintf(
            overlay, sizeof(overlay),
            "CPU Path Traced | %s | %s%s\n%u / %d SPP (%.1f%%) | %dx%d -> %dx%d | Seed %d | Depth %d\nRender %.1f "
            "ms | Denoise %.1f ms | History %zu / %zu\nPaths %llu | Shadow %llu | BVH tests %llu / %llu",
            state, outputNames[cpuPreviewOutput_], filteredOutput ? " + AOV Denoised" : "", completed,
            cpuPreviewSamplesPerPixel_,
            100.0f * static_cast<float>(completed) / std::max(cpuPreviewSamplesPerPixel_, 1),
            cpuPreviewTextureWidth_, cpuPreviewTextureHeight_, width, height, cpuPreviewSeed_, cpuPreviewMaxDepth_,
            statistics ? statistics->renderMilliseconds : 0.0, denoiseMilliseconds, historyAccepted,
            historyRejected, static_cast<unsigned long long>(statistics ? statistics->pathRays : 0U),
            static_cast<unsigned long long>(statistics ? statistics->shadowRays : 0U),
            static_cast<unsigned long long>(statistics ? statistics->bvhTraversal.boundsTests : 0U),
            static_cast<unsigned long long>(statistics ? statistics->bvhTraversal.triangleTests : 0U));
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 padding(7.0f, 5.0f);
        const ImVec2 textSize = ImGui::CalcTextSize(overlay);
        drawList->AddRectFilled(ImVec2(imageMin.x + 8.0f, imageMin.y + 8.0f),
                                ImVec2(imageMin.x + 8.0f + textSize.x + padding.x * 2.0f,
                                       imageMin.y + 8.0f + textSize.y + padding.y * 2.0f),
                                IM_COL32(12, 15, 22, 215), 5.0f);
        drawList->AddText(ImVec2(imageMin.x + 8.0f + padding.x, imageMin.y + 8.0f + padding.y),
                          IM_COL32(235, 239, 247, 255), overlay);
    } else {
        const ImVec2 imageMin = ImGui::GetItemRectMin();
        char overlay[256]{};
        if (previewSettings.vulkanPathTraced) {
            const auto samples = renderer_->gpuPathTracedSamples();
            const auto& stats = renderer_->vulkanStatistics();
            std::snprintf(
                overlay, sizeof(overlay),
                "GPU Path Traced | %dx%d | SPP %u/%d | Depth %d | Seed %d\nGPU/SPP %.2f ms | alloc %.1f MiB%s",
                renderer_->renderWidth(), renderer_->renderHeight(), samples.value_or(0),
                previewSettings.gpuPathTracingSpp, previewSettings.gpuPathTracingDepth,
                previewSettings.gpuPathTracingSeed, stats.gpuMilliseconds,
                static_cast<double>(stats.allocatedBytes) / (1024 * 1024),
                samples.value_or(0) == 0 ? "\nUpdating preview..." : "");
        } else if (previewSettings.vulkanRaster) {
            const auto& stats = renderer_->vulkanStatistics();
            std::snprintf(overlay, sizeof(overlay),
                          "Vulkan Raster | %dx%d | Frame %d @ %d FPS\nCPU %.2f ms | GPU %.2f ms | alloc %.1f MiB",
                          width, height, editorSession_.frame(), editorSession_.framesPerSecond(),
                          stats.cpuMilliseconds, stats.gpuMilliseconds,
                          static_cast<double>(stats.allocatedBytes) / (1024 * 1024));
        } else {
            std::snprintf(overlay, sizeof(overlay), "Raster | %s | %dx%d\nFrame %d @ %d FPS | Denoiser Off | Live",
                          activityName(editorSession_.activity()), width, height, editorSession_.frame(),
                          editorSession_.framesPerSecond());
        }
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 padding(7.0f, 5.0f);
        const ImVec2 textSize = ImGui::CalcTextSize(overlay);
        drawList->AddRectFilled(ImVec2(imageMin.x + 8.0f, imageMin.y + 8.0f),
                                ImVec2(imageMin.x + 8.0f + textSize.x + padding.x * 2.0f,
                                       imageMin.y + 8.0f + textSize.y + padding.y * 2.0f),
                                IM_COL32(12, 15, 22, 215), 5.0f);
        drawList->AddText(ImVec2(imageMin.x + 8.0f + padding.x, imageMin.y + 8.0f + padding.y),
                          IM_COL32(235, 239, 247, 255), overlay);
    }

    SceneEntityId pickedLight = invalidSceneEntityId;
    if (!hideSelectionOutlineForAutomation_) {
        const auto imageMin = ImGui::GetItemRectMin();
        const auto imageMax = ImGui::GetItemRectMax();
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(imageMin, imageMax, true);
        const auto viewProjection =
            previewCamera.projectionMatrix(static_cast<float>(width) / height) * previewCamera.viewMatrix();
        auto project = [&](const glm::vec3& world, ImVec2& point) {
            const glm::vec4 clip = viewProjection * glm::vec4(world, 1.0f);
            if (clip.w <= 0.001f || clip.z < -clip.w || clip.z > clip.w) return false;
            const auto ndc = glm::vec3(clip) / clip.w;
            point = ImVec2(imageMin.x + (ndc.x * 0.5f + 0.5f) * (imageMax.x - imageMin.x),
                           imageMin.y + (0.5f - ndc.y * 0.5f) * (imageMax.y - imageMin.y));
            return true;
        };
        auto segment = [&](glm::vec3 a, glm::vec3 b, ImU32 color) {
            ImVec2 p, q;
            if (project(a, p) && project(b, q)) draw->AddLine(p, q, color, 1.5f);
        };
        float closest = 12.0f * 12.0f;
        for (const auto& entity : scene_.entities()) {
            if (!entity.light || !entity.enabledByPreset || (!entity.visible && entity.id != selectedSceneEntity_))
                continue;
            const auto& light = *entity.light;
            const glm::vec3 origin(entity.worldTransform[3]);
            ImVec2 center;
            if (!project(origin, center)) continue;
            const bool selected = entity.id == selectedSceneEntity_;
            const ImU32 color = entity.visible
                                    ? (selected ? IM_COL32(255, 225, 96, 255) : IM_COL32(255, 199, 100, 255))
                                    : IM_COL32(150, 150, 150, 255);
            draw->AddCircle(center, 6.0f, color, 12, 1.7f);
            for (int i = 0; i < 8; ++i) {
                const float angle = static_cast<float>(i) * 0.78539816f;
                draw->AddLine(ImVec2(center.x + std::cos(angle) * 8, center.y + std::sin(angle) * 8),
                              ImVec2(center.x + std::cos(angle) * 11, center.y + std::sin(angle) * 11), color);
            }
            if (selected) {
                draw->AddText(ImVec2(center.x + 14, center.y - 7), color, entity.name.c_str());
                if (light.type == LocalLightType::Point) {
                    for (int plane = 0; plane < 3; ++plane) {
                        glm::vec3 previous(0.0f);
                        for (int i = 0; i <= 48; ++i) {
                            const float angle = i * 6.2831853f / 48.0f;
                            glm::vec3 offset(0);
                            offset[(plane + 1) % 3] = std::cos(angle) * light.range;
                            offset[(plane + 2) % 3] = std::sin(angle) * light.range;
                            const auto point = origin + offset;
                            if (i) segment(previous, point, color);
                            previous = point;
                        }
                    }
                } else {
                    auto direction = glm::vec3(entity.worldTransform * glm::vec4(0, -1, 0, 0));
                    direction = glm::length(direction) > 1e-6f ? glm::normalize(direction) : glm::vec3(0, -1, 0);
                    auto tangent = glm::normalize(glm::cross(
                        direction, std::abs(direction.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
                    const auto bitangent = glm::cross(direction, tangent);
                    const float angle = glm::radians(light.outerAngleDegrees);
                    const auto end = origin + direction * light.range * std::cos(angle);
                    const float radius = light.range * std::sin(angle);
                    glm::vec3 previous(0.0f);
                    for (int i = 0; i <= 48; ++i) {
                        const float a = i * 6.2831853f / 48.0f;
                        const auto point = end + (tangent * std::cos(a) + bitangent * std::sin(a)) * radius;
                        if (i) segment(previous, point, color);
                        if (i % 12 == 0) segment(origin, point, color);
                        previous = point;
                    }
                    segment(origin, end, color);
                }
            }
            const auto mouse = ImGui::GetIO().MousePos;
            const float distance =
                (mouse.x - center.x) * (mouse.x - center.x) + (mouse.y - center.y) * (mouse.y - center.y);
            if (distance < closest) {
                closest = distance;
                pickedLight = entity.id;
            }
        }
        draw->PopClipRect();
    }
    const bool manipulating = drawTransformGizmo(previewCamera, static_cast<float>(width) / height);
    if (!manipulating && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const ImVec2 imageSize = ImGui::GetItemRectSize();
        const float mouseX =
            previewSettings.vulkanPathTraced ? (mouse.x - min.x) * width / imageSize.x : mouse.x - min.x;
        const float mouseY =
            previewSettings.vulkanPathTraced ? (mouse.y - min.y) * height / imageSize.y : mouse.y - min.y;
        selectEntity(pickedLight != invalidSceneEntityId
                         ? pickedLight
                         : pickEntity(renderItems, width, height, static_cast<int>(mouseX),
                                      height - 1 - static_cast<int>(mouseY)));
        ImGui::SetWindowFocus();
    }
    if (!manipulating && ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        editorSession_.request(
            EditorCommand{EditorCommandType::DeleteEntity, static_cast<std::uint64_t>(selectedSceneEntity_)});
    }
    if (!manipulating && ImGui::IsItemHovered()) {
        ImGuiIO& io = ImGui::GetIO();
        if (io.MouseWheel != 0.0f) {
            camera_.zoom(io.MouseWheel);
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            camera_.orbit(-io.MouseDelta.x * 0.007f, -io.MouseDelta.y * 0.007f);
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            camera_.pan(io.MouseDelta.x, io.MouseDelta.y);
        }
    }
    if (!manipulating && ImGui::IsMouseDown(ImGuiMouseButton_Right)) updateViewportCameraNavigation();
    if (rendererSettings_.showAxes) {
        drawOrientationGizmo();
    }
    ImGui::End();
}

void Application::updateViewportCameraNavigation() {
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || io.WantTextInput || io.KeyCtrl ||
        io.KeyAlt || io.KeySuper || ImGui::IsAnyItemActive() || frameDeltaTime_ <= 0.0f) {
        return;
    }

    float forward = 0.0f;
    float right = 0.0f;
    if (ImGui::IsKeyDown(ImGuiKey_W)) forward += 1.0f;
    if (ImGui::IsKeyDown(ImGuiKey_S)) forward -= 1.0f;
    if (ImGui::IsKeyDown(ImGuiKey_D)) right += 1.0f;
    if (ImGui::IsKeyDown(ImGuiKey_A)) right -= 1.0f;
    float up = 0.0f;
    if (ImGui::IsKeyDown(ImGuiKey_Space)) up += 1.0f;
    if (ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift)) up -= 1.0f;
    const float lengthSquared = forward * forward + right * right + up * up;
    if (lengthSquared <= 0.0f) return;

    const float inverseLength = 1.0f / std::sqrt(lengthSquared);
    forward *= inverseLength;
    right *= inverseLength;
    up *= inverseLength;
    const float speed = std::clamp(camera_.orbitState().distance * 0.8f, 1.5f, 30.0f) * frameDeltaTime_;
    camera_.moveLocal(forward * speed, right * speed, up * speed);
}

void Application::drawOrientationGizmo() {
    const ImVec2 imageMin = ImGui::GetItemRectMin();
    const ImVec2 imageMax = ImGui::GetItemRectMax();
    if (imageMax.x - imageMin.x < 120.0f || imageMax.y - imageMin.y < 120.0f) {
        return;
    }

    struct AxisGuide {
        glm::vec3 direction;
        const char* label;
        ImU32 color;
        glm::vec3 cameraDirection{0.0f};
    };
    std::array<AxisGuide, 3> axes{AxisGuide{{1.0f, 0.0f, 0.0f}, "X", IM_COL32(255, 20, 36, 255)},
                                  AxisGuide{{0.0f, 1.0f, 0.0f}, "Y", IM_COL32(26, 255, 56, 255)},
                                  AxisGuide{{0.0f, 0.0f, 1.0f}, "Z", IM_COL32(20, 86, 255, 255)}};
    const glm::mat3 viewRotation(camera_.viewMatrix());
    for (AxisGuide& axis : axes) {
        axis.cameraDirection = viewRotation * axis.direction;
    }
    std::sort(axes.begin(), axes.end(), [](const AxisGuide& left, const AxisGuide& right) {
        return left.cameraDirection.z < right.cameraDirection.z;
    });

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 center(imageMin.x + 58.0f, imageMax.y - 58.0f);
    constexpr float radius = 38.0f;
    drawList->AddCircleFilled(center, 49.0f, IM_COL32(15, 16, 18, 110), 48);
    drawList->AddCircle(center, 49.0f, IM_COL32(130, 140, 155, 80), 48, 1.0f);
    for (const AxisGuide& axis : axes) {
        const ImVec2 endpoint(center.x + axis.cameraDirection.x * radius,
                              center.y - axis.cameraDirection.y * radius);
        const float dx = endpoint.x - center.x;
        const float dy = endpoint.y - center.y;
        const float projectedLength = std::sqrt(dx * dx + dy * dy);
        // A view-aligned axis collapses to the origin; never normalize it or
        // fabricate an arrow pointing in an unrelated screen direction.
        if (projectedLength > 1.0f) {
            const float ux = dx / projectedLength;
            const float uy = dy / projectedLength;
            const float headLength = std::min(9.0f, projectedLength * 0.45f);
            const float headWidth = headLength * 0.45f;
            const ImVec2 base(endpoint.x - ux * headLength, endpoint.y - uy * headLength);
            drawList->AddLine(center, endpoint, axis.color, 2.0f);
            drawList->AddLine(endpoint, {base.x - uy * headWidth, base.y + ux * headWidth}, axis.color, 2.0f);
            drawList->AddLine(endpoint, {base.x + uy * headWidth, base.y - ux * headWidth}, axis.color, 2.0f);
        }
        const ImVec2 textSize = ImGui::CalcTextSize(axis.label);
        const float offsetX = endpoint.x >= center.x ? 7.0f : -textSize.x - 7.0f;
        const float offsetY = endpoint.y >= center.y ? 4.0f : -textSize.y - 4.0f;
        drawList->AddText({endpoint.x + offsetX, endpoint.y + offsetY}, axis.color, axis.label);
    }
    drawList->AddCircleFilled(center, 2.5f, IM_COL32(230, 235, 245, 255), 12);
}

SceneEntityId Application::pickEntity(const std::vector<RenderItem>& items, int width, int height, int x, int y) {
    if (x < 0 || y < 0 || x >= width || y >= height) return invalidSceneEntityId;
    if (!pickingShader_)
        pickingShader_ =
            std::make_unique<Shader>(sourceRoot_ / "shaders/basic.vert", sourceRoot_ / "shaders/editor_pick.frag");
    // Only run on clicks; integer IDs are unaffected by lighting, tone mapping or MSAA.
    GLint previousDraw, previousRead, viewport[4], scissor[4], depthFunc, program, vao;
    GLint cullFace, frontFace, polygon[2], renderbuffer, packAlignment;
    GLboolean depthMask, colorMask[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_SCISSOR_BOX, scissor);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
    glGetIntegerv(GL_FRONT_FACE, &frontFace);
    glGetIntegerv(GL_POLYGON_MODE, polygon);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE), scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
    GLuint framebuffer = 0, color = 0, depthBuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_R32UI, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    glGenRenderbuffers(1, &depthBuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthBuffer);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    GLuint hit = 0;
    if (complete) {
        glViewport(0, 0, width, height);
        glEnable(GL_SCISSOR_TEST);
        glScissor(x, y, 1, 1);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glFrontFace(GL_CCW);
        const GLuint zero[4]{};
        const float farDepth = 1.0f;
        glClearBufferuiv(GL_COLOR, 0, zero);
        glClearBufferfv(GL_DEPTH, 0, &farDepth);
        pickingShader_->use();
        pickingShader_->setMat4("uView", camera_.viewMatrix());
        pickingShader_->setMat4("uProjection", camera_.projectionMatrix(static_cast<float>(width) / height));
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            if (!item.visible || !item.model) continue;
            pickingShader_->setInt("uPickIndex", static_cast<int>(i + 1));
            pickingShader_->setMat4("uModel", item.modelMatrix);
            item.model->drawOpaque(*pickingShader_, glm::vec3(1.0f), rendererSettings_.cullBackFaces);
            for (std::size_t mesh = 0; mesh < item.model->transparentSubmeshCount(); ++mesh)
                item.model->drawTransparentSubmesh(*pickingShader_, glm::vec3(1.0f), mesh,
                                                   rendererSettings_.cullBackFaces);
        }
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &hit);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, previousDraw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, previousRead);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
    glDeleteRenderbuffers(1, &color);
    glDeleteRenderbuffers(1, &depthBuffer);
    glDeleteFramebuffers(1, &framebuffer);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    const auto restore = [](GLenum cap, GLboolean enabled) {
        if (enabled)
            glEnable(cap);
        else
            glDisable(cap);
    };
    restore(GL_DEPTH_TEST, depth);
    restore(GL_BLEND, blend);
    restore(GL_CULL_FACE, cull);
    restore(GL_SCISSOR_TEST, scissorEnabled);
    glDepthFunc(depthFunc);
    glDepthMask(depthMask);
    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    glCullFace(cullFace);
    glFrontFace(frontFace);
    glPolygonMode(GL_FRONT_AND_BACK, polygon[0]);
    glUseProgram(program);
    glBindVertexArray(vao);
    glPixelStorei(GL_PACK_ALIGNMENT, packAlignment);
    if (!complete) throw std::runtime_error("Editor picking framebuffer is incomplete");
    return hit > 0 && hit <= items.size() ? items[hit - 1].entityId : invalidSceneEntityId;
}

void Application::drawCpuExportDialog() {
    constexpr const char* popup = "CPU path traced export###CpuExport";
    if (openCpuExportDialog_) {
        openCpuExportDialog_ = false;
        ImGui::OpenPopup(popup);
    }
    ImGui::SetNextWindowSize(ImVec2(470, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped(
        "%s",
        EditorUi::chinese
            ? "渲染当前场景与相机的快照并保存 PNG，不切换视口后端。"
            : "Render a snapshot of the current scene and camera to PNG without changing the viewport backend.");
    ImGui::BeginDisabled(cpuExportPending_);
    ImGui::InputInt(EditorUi::chinese ? "宽度" : "Width", &cpuExportWidth_);
    ImGui::InputInt(EditorUi::chinese ? "高度" : "Height", &cpuExportHeight_);
    ImGui::InputInt("SPP", &cpuExportSpp_);
    ImGui::InputInt(EditorUi::chinese ? "光路深度" : "Depth", &cpuExportDepth_);
    const bool valid = cpuExportWidth_ > 0 && cpuExportWidth_ <= 4096 && cpuExportHeight_ > 0 &&
                       cpuExportHeight_ <= 4096 && cpuExportSpp_ > 0 && cpuExportSpp_ <= 65536 &&
                       cpuExportDepth_ > 0 && cpuExportDepth_ <= 64;
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button(EditorUi::chinese ? "渲染并另存为…" : "Render and save as...")) {
        std::string error;
        const auto path = saveCpuRenderFileDialog(nextScreenshotPath(), error);
        if (path) {
            try {
                if (scene_.hasShaderMaterials())
                    throw std::runtime_error("CPU export does not support GLSL ShaderScene / ShaderMaterial");
                if (path->extension() != ".png" && path->extension() != ".PNG")
                    throw std::runtime_error("CPU image export requires a .png filename");
                pathtracer::RenderSettings settings;
                settings.width = static_cast<std::uint32_t>(cpuExportWidth_);
                settings.height = static_cast<std::uint32_t>(cpuExportHeight_);
                settings.samplesPerPixel = static_cast<std::uint32_t>(cpuExportSpp_);
                settings.maxDepth = static_cast<std::uint32_t>(cpuExportDepth_);
                settings.lightSelectionStrategy = pathtracer::LightSelectionStrategy::PowerWeighted;
                settings.ggxSamplingStrategy = pathtracer::GgxSamplingStrategy::VisibleNormals;
                auto snapshot = pathtracer::captureSceneSnapshot(
                    scene_, camera_, static_cast<float>(cpuExportWidth_) / cpuExportHeight_, rendererSettings_);
                cpuExportTask_.start(std::move(snapshot), settings);
                cpuExportPath_ = *path;
                cpuExportPending_ = true;
                cpuExportCancelled_ = false;
                cpuExportMessage_.clear();
            } catch (const std::exception& failure) {
                cpuExportMessage_ = std::string("CPU export failed: ") + failure.what();
            }
        } else if (!error.empty())
            cpuExportMessage_ = error;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (!valid)
        ImGui::TextWrapped("%s", EditorUi::chinese ? "尺寸范围 1–4096，SPP 1–65536，深度 1–64。"
                                                   : "Dimensions: 1–4096; SPP: 1–65536; depth: 1–64.");
    if (cpuExportPending_) {
        const auto progress = cpuExportTask_.progressSnapshot();
        ImGui::ProgressBar(static_cast<float>(progress->image.completedSamples) / cpuExportSpp_);
        if (ImGui::Button(EditorUi::chinese ? "取消渲染" : "Cancel render")) {
            cpuExportCancelled_ = true;
            cpuExportTask_.cancel();
        }
        if (progress->status == pathtracer::RenderStatus::Completed ||
            progress->status == pathtracer::RenderStatus::Cancelled ||
            progress->status == pathtracer::RenderStatus::Failed) {
            cpuExportPending_ = false;
            try {
                if (cpuExportCancelled_ || progress->status == pathtracer::RenderStatus::Cancelled)
                    cpuExportMessage_ = "CPU export cancelled; no image saved.";
                else if (progress->status == pathtracer::RenderStatus::Failed)
                    cpuExportMessage_ = "CPU export failed: " + progress->error;
                else {
                    auto stem = cpuExportPath_;
                    stem.replace_extension();
                    pathtracer::writeRenderOutput(progress->image, pathtracer::RenderOutput::Beauty, stem,
                                                  {pathtracer::RenderFileFormat::Png});
                    cpuExportMessage_ = "Saved CPU path traced PNG: " + cpuExportPath_.u8string();
                }
            } catch (const std::exception& failure) {
                cpuExportMessage_ = std::string("CPU export failed: ") + failure.what();
            }
            statusMessage_ = cpuExportMessage_;
        }
    }
    if (!cpuExportMessage_.empty()) ImGui::TextWrapped("%s", cpuExportMessage_.c_str());
    ImGui::BeginDisabled(cpuExportPending_);
    if (ImGui::Button(EditorUi::chinese ? "关闭" : "Close")) ImGui::CloseCurrentPopup();
    ImGui::EndDisabled();
    ImGui::EndPopup();
}
