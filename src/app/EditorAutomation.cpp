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
#include "app/EditorAutomation.h"
#include "render/OpenGlDebug.h"
#include <fstream>
#include <iomanip>

Application::Automation::Automation(Application& owner, std::chrono::steady_clock::time_point startup)
    : app(owner), benchmarkStartup(startup) {
    if (thumbnailAcceptance) {
        app.focusAssetsTab_ = true;
        app.contentCategory_ = static_cast<int>(WorkspaceAssetCategory::Scenes);
        app.contentFolder_.clear();
        app.resetEditorLayout_ = true;
    }
    if (bufferAcceptance || std::getenv("MYRENDERER_BUFFER_DRAWER_INTERACTION")) app.focusBuffersTab_ = true;
    if (std::getenv("IRIS_VULKAN_UI_TEST") || std::getenv("IRIS_GPU_PT_UI_TEST")) smokeTestFrames = 28;
    if (std::getenv("IRIS_VULKAN_RAY_QUERY_UI_TEST")) smokeTestFrames = 28;
    if (transformStep >= 0) smokeTestFrames = 42;
    if (std::getenv("IRIS_GPU_PT_QUEUE_TEST") || std::getenv("IRIS_GPU_PT_EXPORT")) smokeTestFrames = -1;
    if (const char* extra = std::getenv("MYRENDERER_APPEND_TEST")) {
        app.droppedModelPaths_.push_back(std::filesystem::u8path(extra));
    }

    if (app.benchmarkMode_) applyBenchmarkOverrides();
    benchmarkOriginalScene = app.currentScenePath_;
    benchmarkOriginalCamera = app.camera_.orbitState();
    benchmarkOriginalLight = app.rendererSettings_.lightDirection;
    benchmarkOriginalWidth = app.renderWidthOverride_;
    benchmarkOriginalHeight = app.renderHeightOverride_;
    if (benchmarkTransitions && (benchmarkOriginalScene.empty() || !alternate || app.scene_.entities().empty()))
        throw std::runtime_error(
            "Transition benchmark requires an original mesh Scene and IRIS_BENCHMARK_ALTERNATE_SCENE");
    benchmarkEntity = app.scene_.entities().empty() ? invalidSceneEntityId : app.scene_.entities().front().id;
    benchmarkTranslation =
        app.scene_.entities().empty() ? glm::vec3(0) : app.scene_.entities().front().transform.translation;
    if (const char* destination = std::getenv("MYRENDERER_SCENE_ROUNDTRIP")) {
        const auto path = std::filesystem::absolute(std::filesystem::u8path(destination)).lexically_normal();
        EditorCommand save{EditorCommandType::SaveScene};
        save.text = path.generic_u8string();
        app.editorSession_.request(save);
        app.processEditorCommands();
        if (app.currentScenePath_ != path)
            throw std::runtime_error("Scene roundtrip save failed: " + app.statusMessage_);
        app.editorSession_.request(EditorCommand{EditorCommandType::NewScene});
        app.processEditorCommands();
        app.processEditorCommands();
        EditorCommand reopen{EditorCommandType::OpenSceneAsset};
        reopen.text = path.generic_u8string();
        app.editorSession_.request(reopen);
        app.processEditorCommands();
        app.processEditorCommands();
        if (app.currentScenePath_ != path)
            throw std::runtime_error("Scene roundtrip reopen failed: " + app.statusMessage_);

        std::cout << "GUI Scene save / reopen: PASS\n";
    }
    if (std::getenv("MYRENDERER_CPU_PREVIEW_STEP")) {
        app.editorSession_.request(EditorCommand{EditorCommandType::Step});
        app.processEditorCommands();
    }
}

void Application::Automation::scheduleRecovery() {
    if (!recoveryScheduled && app.model_ != nullptr && !app.pendingModelImport_.has_value()) {
        recoveryScheduled = app.loadModel(recoveryModel);
    }
}

void Application::Automation::beforeGui() {
    if (app.objectMotionDemoEnabled_ && app.model_ != nullptr && !app.pendingModelImport_.has_value()) {
        app.modelRotationDegrees_.y = static_cast<float>(app.objectMotionDemoFrame_++ * 6);
    }
    if (app.cameraHeightDemoStep_ != 0.0f) {
        app.camera_.moveLocal(0.0f, 0.0f, app.cameraHeightDemoStep_);
    }
    if (app.benchmarkMode_ && std::getenv("IRIS_BENCHMARK_PT_MOTION")) {
        auto pose = benchmarkOriginalCamera;
        pose.yawDegrees += .2f * static_cast<float>(app.benchmarkRenderedFrames_ + 1);
        app.camera_.setOrbitState(pose);
        benchmarkCameraInputSeconds = glfwGetTime();
    } else if (app.temporalMotionDemoEnabled_) {
        app.camera_.orbit(0.012f, 0.0f);
    }
    if (lightAcceptanceDirectory && !lightAcceptanceDone && !app.pendingModelImport_.has_value() &&
        !app.scene_.entities().empty()) {
        lightAcceptancePassed = app.runLightEntityAcceptance(std::filesystem::u8path(lightAcceptanceDirectory));
        lightAcceptanceDone = true;
        app.pendingScreenshotWarmupFrames_ = app.pendingEditorScreenshotWarmupFrames_ = 2;
    }

    if (renderdocCaptureRequested && !renderdocCaptureTriggered && !app.pendingModelImport_.has_value() &&
        (!app.scene_.entities().empty())) {
        renderdocCaptureTriggered = triggerRenderDocFrameCapture();
        if (!renderdocCaptureTriggered) {
            std::cerr << "RenderDoc capture requested but injection API is unavailable\n";
            glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
        }
    }
}

void Application::Automation::injectInput() {
    // Centered cube, default orbit. Send real ImGui input after GLFW polling.
    if (transformStep >= 0 && transformStep < 36 && !app.pendingModelImport_) {
        auto* viewport = ImGui::FindWindowByName(EditorUi::label("Scene###Viewport"));
        auto* cube = app.scene_.find(app.primaryEntity_);
        if (!viewport || !cube || viewport->Size.y < 200) return;
        const auto& t = cube->transform;
        const int action = transformStep / 6, phase = transformStep % 6;
        if (phase == 5) {
            const bool checks[] = {
                t.scale.x == 1 && t.scale.y > 1 && t.scale.z == 1,
                t.scale.x > 1 && t.scale.x == t.scale.z && std::abs(t.scale.y / t.scale.x - std::exp2(.2f)) < .001f,
                glm::length(t.rotationDegrees) > 1,
                glm::length(t.translation) == 0,
                t.translation.y > 0 && t.translation.x == 0 && t.translation.z == 0,
                t.translation.x != 0 && t.translation.z != 0};
            if (!checks[action] || app.selectedSceneEntity_ != cube->id || app.transformDrag_)
                throw std::runtime_error("Transform interaction failed at step " + std::to_string(action));
            std::cout << "Transform interaction " << action << " PASS" << std::endl;
        }
        const ImGuiKey keys[] = {ImGuiKey_R, ImGuiKey_R, ImGuiKey_E, ImGuiKey_W, ImGuiKey_W, ImGuiKey_W};
        const float offsets[] = {-48, 0, -67, 0, -48, -20};
        const bool horizontal = action == 2 || action == 3 || action == 5;
        const float delta = phase >= 2 ? 20.f : 0.f;
        const auto center = viewport->Pos;
        auto& io = ImGui::GetIO();
        io.ClearEventsQueue();
        io.ConfigInputTrickleEventQueue = false;
        io.AddFocusEvent(true);
        io.AddMousePosEvent(center.x + viewport->Size.x * .5f + (horizontal ? delta : 0),
                            center.y + (viewport->Size.y + 58) * .5f + offsets[action] - (horizontal ? 0 : delta));
        io.AddKeyEvent(keys[action], phase == 0);
        io.AddKeyEvent(ImGuiKey_Escape, action == 3 && phase == 3);
        io.AddMouseButtonEvent(0, phase >= 1 && phase <= 3);
        ++transformStep;
    }
    if (std::getenv("IRIS_GPU_PT_SPATIAL_UI_TEST") || std::getenv("IRIS_GPU_PT_TEMPORAL_UI_TEST")) {
        auto& input = app.spatialInput_;
        if (input.phase > 0) {
            auto& io = ImGui::GetIO();
            io.ClearEventsQueue();
            io.ConfigInputTrickleEventQueue = false;
            io.AddFocusEvent(true);
            io.AddMousePosEvent(input.button.x, input.button.y);
            input.mouseDown = input.phase < 7 && input.phase % 2 == 1 && !input.mouseDown;
            io.AddMouseButtonEvent(0, input.mouseDown);
        }
    }
    if (std::getenv("IRIS_GPU_PT_GUIDE_CUT_TEST")) {
        auto& input = app.guideCutInput_;
        if (input.phase >= 3) {
            auto& io = ImGui::GetIO();
            // Inject after GLFW polling so its physical cursor fallback cannot
            // overwrite the test's position between mouse press and release.
            io.ClearEventsQueue();
            io.ConfigInputTrickleEventQueue = false;
            io.AddFocusEvent(true);
            io.AddMousePosEvent(input.button.x, input.button.y);
            input.mouseDown = input.phase == 4 && !input.mouseDown;
            io.AddMouseButtonEvent(0, input.mouseDown);
        }
    }
}

void Application::Automation::capture(int framebufferWidth, int framebufferHeight) {
    if (thumbnailAcceptance) {
        const ImGuiWindow* workspace = ImGui::FindWindowByName(EditorUi::label("Project###Workspace"));
        const ImGuiWindow* viewport = ImGui::FindWindowByName(EditorUi::label("Scene###Viewport"));
        int windowWidth = 0, windowHeight = 0;
        glfwGetWindowSize(app.window_, &windowWidth, &windowHeight);
        if (workspace != nullptr && viewport != nullptr && workspace->Size.y > 0.0f) {
            thumbnailLayoutChecked = true;
            thumbnailLayoutPassed =
                windowWidth == 1100 && windowHeight == 680 &&
                workspace->Size.x >= EditorUi::minimumDockedPanelSize.x && workspace->Size.y >= 250.0f &&
                viewport->Size.x >= EditorUi::minimumDockedPanelSize.x && viewport->Size.y > workspace->Size.y;
        }
    }
    if (bufferAcceptance && !app.pendingModelImport_.has_value() && !app.scene_.entities().empty()) {
        auto require = [&](bool ok, const char* message) {
            if (!ok) {
                bufferAcceptancePassed = false;
                std::cerr << "Buffer preview: " << message << '\n';
            }
        };
        if (bufferAcceptancePhase == 0 && app.renderer_->bufferPreviewTextures()[0]) {
            auto state = [] {
                std::array<GLint, 18> values{};
                const std::array<GLenum, 13> keys{GL_DRAW_FRAMEBUFFER_BINDING,
                                                  GL_READ_FRAMEBUFFER_BINDING,
                                                  GL_CURRENT_PROGRAM,
                                                  GL_VERTEX_ARRAY_BINDING,
                                                  GL_ACTIVE_TEXTURE,
                                                  GL_TEXTURE_BINDING_2D,
                                                  GL_PACK_ALIGNMENT,
                                                  GL_DEPTH_WRITEMASK,
                                                  GL_BLEND_SRC_RGB,
                                                  GL_BLEND_DST_RGB,
                                                  GL_BLEND_SRC_ALPHA,
                                                  GL_BLEND_DST_ALPHA,
                                                  GL_BLEND_EQUATION_RGB};
                for (std::size_t i = 0; i < keys.size(); ++i) glGetIntegerv(keys[i], &values[i]);
                glGetIntegerv(GL_VIEWPORT, values.data() + 13);
                values[17] = glIsEnabled(GL_DEPTH_TEST) | (glIsEnabled(GL_BLEND) << 1) |
                             (glIsEnabled(GL_CULL_FACE) << 2) | (glIsEnabled(GL_SCISSOR_TEST) << 3) |
                             (glIsEnabled(GL_FRAMEBUFFER_SRGB) << 4);
                return values;
            };
            auto pixels = [&] {
                GLint texture, pack;
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
                glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
                std::vector<unsigned char> rgba(static_cast<std::size_t>(app.renderer_->renderWidth()) *
                                                app.renderer_->renderHeight() * 4U);
                glBindTexture(GL_TEXTURE_2D, app.renderer_->colorTexture());
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
                glPixelStorei(GL_PACK_ALIGNMENT, pack);
                return rgba;
            };
            const auto beforeState = state();
            const auto beforePixels = pixels();
            require(app.renderer_->updateBufferPreviews(96, 54), "Deferred preview unavailable");
            require(state() == beforeState, "inspection leaked OpenGL state");
            require(pixels() == beforePixels, "inspection changed final scene pixels");
            require(app.renderer_->bufferPreviewTextures()[5] != 0U, "SSAO buffer missing when enabled");
            app.rendererSettings_.renderPath = RenderPath::Forward;
            bufferAcceptancePhase = 1;
        } else if (bufferAcceptancePhase == 1) {
            require(!app.renderer_->updateBufferPreviews(96, 54), "Forward exposed stale Deferred buffers");
            require(std::all_of(app.renderer_->bufferPreviewTextures().begin(),
                                app.renderer_->bufferPreviewTextures().end(),
                                [](unsigned int id) { return id == 0U; }),
                    "unavailable path retained a preview");
            app.rendererSettings_.renderPath = RenderPath::Deferred;
            app.rendererSettings_.ssaoEnabled = false;
            bufferAcceptancePhase = 2;
        } else if (bufferAcceptancePhase == 2) {
            require(app.renderer_->updateBufferPreviews(64, 36),
                    "Deferred preview failed after path switch / resize");
            require(app.renderer_->bufferPreviewTextures()[5] == 0U, "disabled SSAO retained an old image");
            const auto ids = app.renderer_->bufferPreviewTextures();
            app.renderer_->clearBufferPreviews();
            for (auto id : ids)
                if (id) require(glIsTexture(id) == GL_FALSE, "closing inspection retained a GPU texture");
            require(app.renderer_->updateBufferPreviews(160, 90), "preview failed after destroy / recreate");
            require(glGetError() == GL_NO_ERROR, "OpenGL error during preview lifecycle");
            std::cout << "Buffer preview acceptance: " << (bufferAcceptancePassed ? "PASS" : "FAIL") << '\n';
            bufferAcceptancePhase = 3;
        }
    }

    const auto captureSamples = app.renderer_->gpuPathTracedSamples();
    gpuViewportActive = app.editorSession_.backend() == EditorRenderBackend::GpuPathTraced &&
                        (app.viewportRenderMode_ != 1 || app.benchmarkMode_ || app.referenceComparisonMode_);
    const bool gpuCaptureReady =
        (!gpuViewportActive || (captureSamples && *captureSamples > 0)) &&
        (!std::getenv("IRIS_GPU_PT_EXPORT") ||
         (captureSamples && *captureSamples >= static_cast<unsigned>(app.rendererSettings_.gpuPathTracingSpp)));
    thumbnailReady = std::any_of(app.uploadedThumbnails_.begin(), app.uploadedThumbnails_.end(),
                                 [](const auto& entry) { return entry.second.texture != 0U; });
    if (!app.pendingEditorScreenshotPath_.empty() && gpuCaptureReady && !app.pendingModelImport_.has_value() &&
        !app.cpuPreviewSingleFrameRefresh_ && (!cpuPreviewSmoke || app.cpuPreviewUploadedSamples_ > 0U) &&
        (!thumbnailAcceptance || thumbnailReady) && app.pendingEditorScreenshotWarmupFrames_ > 0) {
        --app.pendingEditorScreenshotWarmupFrames_;
    } else if (!app.pendingEditorScreenshotPath_.empty() && gpuCaptureReady &&
               !app.pendingModelImport_.has_value() && !app.cpuPreviewSingleFrameRefresh_ &&
               (!cpuPreviewSmoke || app.cpuPreviewUploadedSamples_ > 0U) &&
               (!thumbnailAcceptance || thumbnailReady)) {
        std::string screenshotError;
        if (app.renderer_->saveEditorScreenshot(app.pendingEditorScreenshotPath_, framebufferWidth,
                                                framebufferHeight, screenshotError)) {
            std::cout << "Saved editor screenshot: " << app.pendingEditorScreenshotPath_.string() << '\n';
        } else {
            std::cerr << "Editor screenshot failed: " << screenshotError << '\n';
        }
        app.pendingEditorScreenshotPath_.clear();
    }
}

void Application::Automation::endFrame(double cpuFrameStart, double measuredCpuTime) {
    if (app.benchmarkMode_) recordBenchmark(cpuFrameStart, measuredCpuTime);
    if (smokeTestFrames > 0 && !app.pendingModelImport_.has_value() && app.droppedModelPaths_.empty()) {
        if (thumbnailAcceptance && !thumbnailReady) {
            if (std::chrono::steady_clock::now() >= thumbnailDeadline) {
                std::cerr << "Thumbnail acceptance timed out before a raster upload\n";
                glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
            }
        } else if (cpuPreviewSmoke && app.cpuPreviewUploadedSamples_ == 0U) {
            if (std::chrono::steady_clock::now() >= cpuPreviewSmokeDeadline) {
                std::cerr << "CPU preview smoke timed out before an OpenGL upload\n";
                glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
            }
        } else if (gpuViewportActive &&
                   (!app.pendingScreenshotPath_.empty() || !app.pendingEditorScreenshotPath_.empty())) {
            if (std::chrono::steady_clock::now() >= gpuScreenshotDeadline)
                throw std::runtime_error("GPU preview screenshot timed out before a completed image");
        } else if (--smokeTestFrames == 0) {
            glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
        }
    }
}

int Application::Automation::finish() {
    if (transformStep >= 0 && transformStep != 36) return 1;
    const bool recoveryPassed =
        recoveryModel.empty() || (recoveryScheduled && app.lastLoadFailed_ && app.model_ != nullptr);
    bool appendPassed = true;
    if (std::getenv("MYRENDERER_APPEND_TEST") && !app.lastLoadFailed_) {
        const SceneEntity* primary = app.scene_.find(app.primaryEntity_);
        const SceneEntity* added = app.scene_.find(app.selectedSceneEntity_);
        appendPassed = primary && added && primary->id != added->id && primary->model != added->model &&
                       app.importedModels_.size() == 1;
        const auto items = app.buildRenderItems();
        appendPassed = appendPassed && items.size() >= 2;
        std::cout << "Append scene validation: " << (appendPassed ? "PASS" : "FAIL") << '\n';
    }
    const bool interactionsPassed =
        !std::getenv("MYRENDERER_EDITOR_INTERACTION_TEST") || app.editorInteractionRegression();
    const bool referenceComparisonPassed =
        !app.referenceComparisonMode_ || (app.referenceComparisonComplete_ && !app.referenceComparisonFailed_);
    const bool cpuPreviewSmokePassed = !cpuPreviewSmoke || app.cpuPreviewUploadedSamples_ > 0U;
    const bool thumbnailAcceptancePassed =
        !thumbnailAcceptance || (thumbnailLayoutChecked && thumbnailLayoutPassed &&
                                 std::any_of(app.uploadedThumbnails_.begin(), app.uploadedThumbnails_.end(),
                                             [](const auto& entry) { return entry.second.texture != 0U; }));
    if (thumbnailAcceptance) {
        const ImGuiWindow* workspace = ImGui::FindWindowByName(EditorUi::label("Project###Workspace"));
        const ImGuiWindow* viewport = ImGui::FindWindowByName(EditorUi::label("Scene###Viewport"));
        std::cout << "1100x680 thumbnail layout and upload: " << (thumbnailAcceptancePassed ? "PASS" : "FAIL")
                  << " (checked=" << thumbnailLayoutChecked << ", layout=" << thumbnailLayoutPassed
                  << ", workspace=" << (workspace == nullptr ? 0.0f : workspace->Size.x) << "x"
                  << (workspace == nullptr ? 0.0f : workspace->Size.y)
                  << ", viewport=" << (viewport == nullptr ? 0.0f : viewport->Size.x) << "x"
                  << (viewport == nullptr ? 0.0f : viewport->Size.y)
                  << ", uploads=" << app.uploadedThumbnails_.size() << ")\n";
    }
    if (lightUiInteraction && !app.lightUiInteractionComplete_)
        std::cerr << "Light UI incomplete: phase=" << app.lightUiInteractionPhase_ << '\n';
    return recoveryPassed && appendPassed && interactionsPassed &&
                   (!renderdocCaptureRequested || renderdocCaptureTriggered) && referenceComparisonPassed &&
                   cpuPreviewSmokePassed && thumbnailAcceptancePassed &&
                   (!bufferAcceptance || (bufferAcceptancePhase == 3 && bufferAcceptancePassed)) &&
                   (!std::getenv("MYRENDERER_BUFFER_DRAWER_INTERACTION") || app.bufferDrawerInteractionComplete_) &&
                   (!lightAcceptanceDirectory || (lightAcceptanceDone && lightAcceptancePassed)) &&
                   (!lightUiInteraction || app.lightUiInteractionComplete_)
               ? 0
               : 2;
}
