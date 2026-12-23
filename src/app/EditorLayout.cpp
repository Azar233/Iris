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
#include "asset/StbImageCompat.h"
#include "app/FileDialog.h"
#include "app/StatePaths.h"
#include <cstring>

namespace {
using EditorUi::EditorIcon;
using EditorUi::iconUv;
bool hasUndersizedDockLeaf(const ImGuiDockNode* node) {
    if (node == nullptr) return true;
    if (node->IsSplitNode()) {
        return hasUndersizedDockLeaf(node->ChildNodes[0]) || hasUndersizedDockLeaf(node->ChildNodes[1]);
    }
    if (node->Windows.empty()) return false;
    return node->Size.x + 8.0f < EditorUi::minimumDockedPanelSize.x ||
           node->Size.y + 8.0f < EditorUi::minimumDockedPanelSize.y;
}

const char* backendName(EditorRenderBackend backend) {
    switch (backend) {
        case EditorRenderBackend::Raster:
            return "Raster";
        case EditorRenderBackend::CpuPathTraced:
            return "CPU Path Traced";
        case EditorRenderBackend::GpuPathTraced:
            return "GPU Path Traced";
        case EditorRenderBackend::VulkanRaster:
            return "Vulkan Raster";
    }
    return "Unknown";
}

bool iconButton(unsigned int texture, const char* id, EditorIcon icon, const char* tooltip, bool active = false) {
    if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.37f, 0.59f, 1.0f));
    const bool clicked = ImGui::ImageButton(id, static_cast<ImTextureID>(static_cast<std::uintptr_t>(texture)),
                                            ImVec2(18.0f, 18.0f), iconUv(icon, false), iconUv(icon, true));
    if (active) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

unsigned int loadEditorIconTexture(const std::filesystem::path& path) {
    int width = 0, height = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.u8string().c_str(), &width, &height, &channels, 4);
    if (pixels == nullptr || width != 256 || height != 128) {
        stbi_image_free(pixels);
        return 0U;
    }
    GLint oldTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(oldTexture));
    stbi_image_free(pixels);
    return texture;
}
} // namespace

void Application::drawEditor(Automation& automation) {
    drawMainMenu();
    drawWorkspaceToolbar();
    processEditorCommands();
    drawEditorLayout();
    if (hierarchyPanelOpen_) drawScenePanel();
    if (assetsPanelOpen_) drawAssetsPanel();
    drawViewportPanel(automation);
    if (inspectorPanelOpen_)
        drawInspectorPanel();
    else
        renderer_->clearBufferPreviews();
    processEditorCommands();
    drawAboutPopup();
}

void Application::drawEditorLayout() {
    const ImGuiID dock = ImGui::DockSpaceOverViewport();
    const ImGuiDockNode* root = ImGui::DockBuilderGetNode(dock);
    const bool explicitReset = resetEditorLayout_;
    const bool layoutNeedsRepair = root == nullptr || !root->IsSplitNode() || hasUndersizedDockLeaf(root);
    if (explicitReset || layoutNeedsRepair) {
        resetEditorLayout_ = false;
        if (explicitReset) {
            hierarchyPanelOpen_ = true;
            inspectorPanelOpen_ = true;
            assetsPanelOpen_ = true;
        }
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
        ImGui::DockBuilderSetNodeSize(dock, workSize);
        ImGuiID center = dock;
        const float rightWidth = std::max(306.0f, workSize.x * 0.22f);
        const float rightRatio = std::min(rightWidth / std::max(workSize.x, 1.0f), 0.38f);
        const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, rightRatio, nullptr, &center);
        const float bottomHeight = std::clamp(workSize.y * 0.26f, 300.0f, 340.0f);
        const float bottomRatio = std::min(bottomHeight / std::max(workSize.y, 1.0f), 0.49f);
        const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, bottomRatio, nullptr, &center);
        const float availableWidth = std::max(workSize.x - rightWidth, 1.0f);
        const float leftWidth = std::max(276.0f, workSize.x * 0.17f);
        const float leftRatio = std::min(leftWidth / availableWidth, 0.32f);
        const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, leftRatio, nullptr, &center);
        ImGui::DockBuilderDockWindow("###Hierarchy", left);
        ImGui::DockBuilderDockWindow("###Inspector", right);
        ImGui::DockBuilderDockWindow("###Viewport", center);
        ImGui::DockBuilderDockWindow("###Workspace", bottom);
        ImGui::DockBuilderFinish(dock);
    }
}

void Application::drawMainMenu() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    const auto newSceneCommand =
        workspaceProject_ ? EditorCommandType::NewProjectScene : EditorCommandType::NewScene;
    if (!ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_N, false)) editorSession_.request(EditorCommand{newSceneCommand});
        if (ImGui::IsKeyPressed(ImGuiKey_O, false))
            editorSession_.request(EditorCommand{EditorCommandType::OpenSceneDialog});
        if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            if (ImGui::GetIO().KeyShift)
                editorSession_.request(EditorCommand{EditorCommandType::SaveSceneAs});
            else
                editorSession_.request(EditorCommand{EditorCommandType::SaveScene});
        }
    }
    if (ImGui::BeginMenu(EditorUi::label("File"))) {
        if (ImGui::MenuItem(EditorUi::label("New project..."), nullptr, false, !pendingModelImport_.has_value())) {
            newProjectFromDialog();
        }
        if (ImGui::MenuItem(EditorUi::label(workspaceProject_ ? "New scene..." : "New empty scene"), "Ctrl+N",
                            false, !pendingModelImport_))
            editorSession_.request(EditorCommand{newSceneCommand});
        ImGui::Separator();
        if (ImGui::MenuItem(EditorUi::label("Open project or scene..."), "Ctrl+O", false,
                            !pendingModelImport_.has_value())) {
            editorSession_.request(EditorCommand{EditorCommandType::OpenSceneDialog});
        }
        const std::filesystem::path recent = recentScenePath();
        if (ImGui::MenuItem(EditorUi::label("Reopen last scene"), nullptr, false,
                            !recent.empty() && std::filesystem::exists(recent) &&
                                !pendingModelImport_.has_value())) {
            EditorCommand command{EditorCommandType::OpenSceneAsset};
            command.text = recent.generic_u8string();
            editorSession_.request(std::move(command));
        }
        if (ImGui::BeginMenu(EditorUi::label(workspaceProject_ ? "Open project scene" : "Open bundled scene"),
                             !availableScenes_.empty())) {
            for (const auto& path : availableScenes_) {
                if (ImGui::MenuItem(path.stem().string().c_str())) {
                    EditorCommand command{EditorCommandType::OpenSceneAsset};
                    command.text = path.generic_u8string();
                    editorSession_.request(std::move(command));
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(EditorUi::label("Save scene"), "Ctrl+S", false, !pendingModelImport_.has_value())) {
            editorSession_.request(EditorCommand{EditorCommandType::SaveScene});
        }
        if (ImGui::MenuItem(EditorUi::label("Save scene as..."), "Ctrl+Shift+S", false,
                            !pendingModelImport_.has_value())) {
            editorSession_.request(EditorCommand{EditorCommandType::SaveSceneAs});
        }
        ImGui::Separator();
        if (ImGui::MenuItem(EditorUi::label("Open model..."), nullptr, false, !pendingModelImport_.has_value())) {
            std::string dialogError;
            const auto selected = openModelFileDialog(dialogError);
            if (selected.has_value()) {
                EditorCommand command{EditorCommandType::ImportModelAsset};
                command.text = selected->generic_u8string();
                editorSession_.request(std::move(command));
            } else if (!dialogError.empty()) {
                statusMessage_ = "Open failed: " + dialogError;
            }
        }
        if (ImGui::BeginMenu(EditorUi::label(workspaceProject_ ? "Open project model" : "Open bundled model"))) {
            for (const auto& path : availableModels_) {
                if (ImGui::MenuItem(path.filename().string().c_str())) {
                    EditorCommand command{EditorCommandType::ImportModelAsset};
                    command.text = path.generic_u8string();
                    editorSession_.request(std::move(command));
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Reset scene to current model", nullptr, false,
                            currentScenePath_.empty() && !currentModelPath_.empty() &&
                                !pendingModelImport_.has_value())) {
            editorSession_.request(EditorCommand{EditorCommandType::ResetSceneModel});
        }
        if (ImGui::MenuItem(EditorUi::label("Save viewport PNG"), nullptr, false, !scene_.entities().empty())) {
            pendingScreenshotPath_ = nextScreenshotPath();
        }
        const bool cpuExportSupported =
            !scene_.entities().empty() && !pendingModelImport_.has_value() && !scene_.hasShaderMaterials();
        if (ImGui::MenuItem(EditorUi::label("Export CPU path traced image..."), nullptr, false,
                            cpuExportSupported)) {
            openCpuExportDialog_ = true;
        }
        if (!cpuExportSupported && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                EditorUi::chinese
                    ? "需要已加载的模型场景；不支持 GLSL ShaderScene / ShaderMaterial。"
                    : "Requires a loaded model scene; GLSL ShaderScene / ShaderMaterial are unsupported.");
        }
        ImGui::Separator();
        if (ImGui::MenuItem(EditorUi::label("Exit"), "Esc")) {
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(EditorUi::label("View"))) {
        if (ImGui::MenuItem(EditorUi::label("Reset camera"), "F")) {
            frameCamera(EditorCameraFrameTarget::Default);
        }

        if (ImGui::MenuItem("Volume glass preset")) {
            editorSession_.request(EditorCommand{EditorCommandType::ApplyScenePreset, 0U, 1U});
        }

        if (ImGui::MenuItem("Local light stress preset")) {
            editorSession_.request(EditorCommand{EditorCommandType::ApplyScenePreset, 0U, 3U});
        }
        if (ImGui::MenuItem("Instance / culling / LOD stress preset")) {
            editorSession_.request(EditorCommand{EditorCommandType::ApplyScenePreset, 0U, 4U});
        }
        ImGui::MenuItem(EditorUi::label("Wireframe"), nullptr, &rendererSettings_.wireframe);
        ImGui::MenuItem(EditorUi::label("Back-face culling"), nullptr, &rendererSettings_.cullBackFaces);
        ImGui::Separator();
        ImGui::MenuItem(EditorUi::label("Ground grid"), nullptr, &rendererSettings_.showGrid);
        ImGui::MenuItem(EditorUi::label("Ground plane"), nullptr, &showGroundPlane_);
        ImGui::MenuItem(EditorUi::label("Comparison object"), nullptr, &showComparisonObject_);
        ImGui::MenuItem(EditorUi::label("Compass"), nullptr, &rendererSettings_.showAxes);
        ImGui::MenuItem(EditorUi::label("Auto rotate"), nullptr, &autoRotate_);
        ImGui::Separator();
        if (ImGui::BeginMenu(EditorUi::label("Panels"))) {
            ImGui::MenuItem(EditorUi::label("Hierarchy###Hierarchy"), nullptr, &hierarchyPanelOpen_);
            ImGui::MenuItem(EditorUi::label("Inspector###Inspector"), nullptr, &inspectorPanelOpen_);
            ImGui::MenuItem(EditorUi::label("Project###Workspace"), nullptr, &assetsPanelOpen_);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(EditorUi::label("Help"))) {
        if (ImGui::MenuItem(EditorUi::label("About Iris"))) {
            showAbout_ = true;
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu(EditorUi::chinese ? "语言" : "Language")) {
        if (ImGui::MenuItem("English", nullptr, !EditorUi::chinese)) EditorUi::setLanguage(false);
        if (ImGui::MenuItem("简体中文", nullptr, EditorUi::chinese, EditorUi::chineseFontAvailable))
            EditorUi::setLanguage(true);
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(EditorUi::label(EditorUi::label("Reset layout")))) resetEditorLayout_ = true;
    const std::string fps = std::to_string(static_cast<int>(ImGui::GetIO().Framerate)) + " FPS";
    ImGui::SetCursorPosX(
        std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - ImGui::CalcTextSize(fps.c_str()).x - 16.0f));
    ImGui::TextDisabled("%s", fps.c_str());
    ImGui::EndMainMenuBar();
    drawCpuExportDialog();
}

void Application::drawWorkspaceToolbar() {
    if (!editorIconLoadAttempted_) {
        editorIconLoadAttempted_ = true;
        editorIconTexture_ = loadEditorIconTexture(sourceRoot_ / "assets/icons/editor-atlas.png");
        if (editorIconTexture_ == 0U) std::cerr << "Editor icon atlas unavailable\n";
    }
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    if (!ImGui::BeginViewportSideBar("##WorkspaceToolbar", viewport, ImGuiDir_Up, 38.0f, flags)) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginMenuBar()) {
        ImGui::TextDisabled("Backend");
        ImGui::SetNextItemWidth(150.0f);
        static int vulkanInteractionPhase = 0;
        const int vulkanInteractionRound = vulkanInteractionPhase / 4;
        const auto clickBackendItem = [&](int phase, ImVec2 a, ImVec2 b) {
            if ((!std::getenv("IRIS_VULKAN_UI_TEST") && !std::getenv("IRIS_GPU_PT_UI_TEST")) ||
                ImGui::GetFrameCount() < 8 || vulkanInteractionRound >= 3)
                return;
            if (phase % 4 == 2 && ImGui::IsWindowAppearing()) return;
            auto& io = ImGui::GetIO();
            if (vulkanInteractionPhase == phase) {
                std::cout << "Vulkan Workspace input phase " << phase << " frame " << ImGui::GetFrameCount()
                          << " at " << (a.x + b.x) * 0.5f << "," << (a.y + b.y) * 0.5f << '\n';
                io.AddFocusEvent(true);
                io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                io.AddMouseButtonEvent(0, true);
                ++vulkanInteractionPhase;
            } else if (vulkanInteractionPhase == phase + 1) {
                io.AddMouseButtonEvent(0, false);
                ++vulkanInteractionPhase;
            }
        };
        static ImVec2 comboMin, comboMax;
        const bool backendCombo = ImGui::BeginCombo("##WorkspaceBackend", backendName(editorSession_.backend()));
        // BeginCombo changes the current window when open. Retain the actual
        // closed control rectangle for the next automated opening click.
        if (!backendCombo) {
            comboMin = ImGui::GetItemRectMin();
            comboMax = ImGui::GetItemRectMax();
        }
        if (backendCombo) {
            for (const auto backend : {EditorRenderBackend::Raster, EditorRenderBackend::VulkanRaster,
                                       EditorRenderBackend::GpuPathTraced}) {
                bool available = true;
#ifndef IRIS_HAS_VULKAN
                if (backend == EditorRenderBackend::VulkanRaster || backend == EditorRenderBackend::GpuPathTraced)
                    available = false;
#endif
                ImGui::BeginDisabled(!available);
                if (ImGui::Selectable(backendName(backend), editorSession_.backend() == backend)) {
                    editorSession_.requestBackend(backend);
                    if (std::getenv("IRIS_GPU_PT_UI_TEST"))
                        std::cout << "GPU PT actual Workspace backend selection: " << backendName(backend)
                                  << " PASS\n";
                    if (std::getenv("IRIS_VULKAN_UI_TEST") && backend == EditorRenderBackend::VulkanRaster)
                        std::cout << "Vulkan actual Workspace backend selection PASS\n";
                    if (std::getenv("IRIS_VULKAN_UI_TEST") && backend == EditorRenderBackend::Raster)
                        std::cout << "Vulkan Workspace return to Raster PASS\n";
                }
                const auto testedBackend = std::getenv("IRIS_GPU_PT_UI_TEST") ? EditorRenderBackend::GpuPathTraced
                                                                              : EditorRenderBackend::VulkanRaster;
                const auto interactionTarget =
                    vulkanInteractionRound == 1 ? EditorRenderBackend::Raster : testedBackend;
                if (backend == interactionTarget && available)
                    clickBackendItem(vulkanInteractionRound * 4 + 2, ImGui::GetItemRectMin(),
                                     ImGui::GetItemRectMax());
                ImGui::EndDisabled();
                if (!available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Vulkan backend unavailable; configure IRIS_ENABLE_VULKAN=ON.");
                }
            }
            ImGui::EndCombo();
        }
        clickBackendItem(vulkanInteractionRound * 4, comboMin, comboMax);

        ImGui::Separator();
        const auto activityButton = [&](EditorActivity activity, const char* label, const char* help) {
            bool selected = editorSession_.activity() == activity;
            if (EditorUi::toolbarToggle(label, &selected) && selected) editorSession_.requestActivity(activity);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
        };
        activityButton(EditorActivity::Edit, "Edit",
                       EditorUi::chinese ? "停止播放并编辑场景。" : "Stop playback and edit the scene.");
        ImGui::SameLine();
        activityButton(EditorActivity::Preview, "Preview",
                       EditorUi::chinese ? "预览场景动画。" : "Preview scene animation.");
        ImGui::SameLine();
        activityButton(EditorActivity::Render, "Render",
                       EditorUi::chinese ? "使用右侧按钮渲染当前帧。" : "Use Render Frame to capture this frame.");

        ImGui::Separator();
        const bool playing = animationPlaying_ && !animationTimeFixed_;
        const bool playClicked =
            editorIconTexture_ != 0U
                ? iconButton(editorIconTexture_, "##Play", EditorIcon::Play,
                             EditorUi::chinese ? "播放／继续动态着色器与模型动画"
                                               : "Play / resume animated shaders and model animation",
                             playing)
                : ImGui::SmallButton("Play");
        if (playClicked) {
            animationEnabled_ = true;
            animationPlaying_ = true;
            animationTimeFixed_ = false;
            editorSession_.requestActivity(EditorActivity::Preview);
            editorSession_.requestPause(false);
        }
        ImGui::SameLine();
        const bool pauseClicked = editorIconTexture_ != 0U
                                      ? iconButton(editorIconTexture_, "##Pause", EditorIcon::Pause,
                                                   EditorUi::chinese ? "暂停并冻结当前画面"
                                                                     : "Pause animated shaders at the current time",
                                                   !playing)
                                      : ImGui::SmallButton("Pause");
        if (pauseClicked) {
            animationPlaying_ = false;
            editorSession_.requestPause(true);
        }
        ImGui::SameLine();
        const bool stepClicked =
            editorIconTexture_ != 0U
                ? iconButton(editorIconTexture_, "##Step", EditorIcon::Step,
                             EditorUi::chinese ? "按时间轴帧率前进一帧"
                                               : "Advance the paused shader by one timeline frame")
                : ImGui::SmallButton("Step");
        if (stepClicked) {
            animationPlaying_ = false;
            editorSession_.requestPause(true);
            editorSession_.request(EditorCommand{EditorCommandType::Step});
        }
        ImGui::SameLine();
        const bool resetClicked = editorIconTexture_ != 0U
                                      ? iconButton(editorIconTexture_, "##Reset", EditorIcon::Reset,
                                                   EditorUi::chinese ? "将着色器时间重置到起始帧"
                                                                     : "Reset shader time to the timeline start")
                                      : ImGui::SmallButton("Reset");
        if (resetClicked) editorSession_.request(EditorCommand{EditorCommandType::Reset});
        ImGui::SameLine();
        if (ImGui::SmallButton("Render Frame")) {
            editorSession_.request(EditorCommand{EditorCommandType::RenderFrame});
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Save the current raster or CPU preview frame.");
        ImGui::SameLine();

        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Submit the configured frame sequence to the render queue.");

        char timeText[32]{};
        std::snprintf(timeText, sizeof(timeText), "%.2fs", animationTimeSeconds_);
        const std::string frameLabel = std::string(timeText) + " | " + editorSession_.taskStatus();
        const float right = ImGui::GetWindowWidth() - ImGui::CalcTextSize(frameLabel.c_str()).x - 12.0f;
        if (right > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(right);
        ImGui::TextDisabled("%s", frameLabel.c_str());
        ImGui::EndMenuBar();
    }
    ImGui::End();
}

void Application::drawAboutPopup() {
    if (showAbout_) {
        ImGui::OpenPopup(EditorUi::label("About Iris"));
        showAbout_ = false;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(EditorUi::label("About Iris"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Iris 0.1.0");
        ImGui::Separator();
        ImGui::Text("A C++17 real-time and offline rendering playground.");
        ImGui::TextWrapped("An independent graphics and rendering project that grew from my experience with the "
                           "XJTU Graphics course framework, Dandelion.");
        if (ImGui::Button(EditorUi::label("Close"), ImVec2(120.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
