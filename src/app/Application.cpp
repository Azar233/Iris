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
#include <cfloat>
#include "asset/BuiltinModels.h"
#include "asset/RuntimePaths.h"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "app/EditorAutomation.h"
#include "app/AppIcon.h"
#include "app/StatePaths.h"
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include "io/AssimpImporter.h"
#include "io/ObjLoader.h"
#include "render/OpenGlDebug.h"
#include "render/Shader.h"

namespace {
const char* glString(unsigned int name) {
    const auto* value = glGetString(name);
    return value == nullptr ? "Unknown" : reinterpret_cast<const char*>(value);
}
} // namespace

Application::Application(bool /*offlineCapture*/) : sourceRoot_(iris::findRuntimeRoot()) {
}

Application::~Application() {
    shutdown();
}

int Application::run(const std::filesystem::path& initialModel) {
    const auto startup = std::chrono::steady_clock::now();
    configureStartup();
    initializeWindow();
    initializeGui();
    initializeRenderer();
    initializeImporters();
    discoverModels();
    bool frameStarterModel = loadStartupScene(initialModel);
    configureCapture();
    previousFrameTime_ = glfwGetTime();
    // Apply scene activity before capture overrides or the first fixed frame can resume.
    processEditorCommands();
    Automation automation(*this, startup);

    while (!glfwWindowShouldClose(window_)) {
        const double cpuFrameStart = glfwGetTime();
        automation.beginFrame();
        glfwPollEvents();
        updateImports(frameStarterModel);
        automation.scheduleRecovery();
        updateAnimation();
        automation.beforeGui();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        automation.injectInput();
        ImGui::NewFrame();
        if (!transformDrag_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
        drawEditor(automation);
        releaseUnusedModels();
        ImGui::Render();

        int framebufferWidth = 0, framebufferHeight = 0;
        glfwGetFramebufferSize(window_, &framebufferWidth, &framebufferHeight);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, framebufferWidth, framebufferHeight);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glClearColor(0.035f, 0.04f, 0.055f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        automation.capture(framebufferWidth, framebufferHeight);
        glfwSwapBuffers(window_);
        const double measuredCpuTime = (glfwGetTime() - cpuFrameStart) * 1000.0;
        cpuFrameTimeMilliseconds_ = cpuFrameTimeMilliseconds_ > 0.0
                                        ? cpuFrameTimeMilliseconds_ * 0.9 + measuredCpuTime * 0.1
                                        : measuredCpuTime;
        automation.endFrame(cpuFrameStart, measuredCpuTime);
    }

    const int result = automation.finish();
    shutdown();
    return result;
}

void Application::updateAnimation() {
    const double currentTime = glfwGetTime();
    const float deltaTime = static_cast<float>(std::min(currentTime - previousFrameTime_, 0.1));
    previousFrameTime_ = currentTime;
    frameDeltaTime_ = deltaTime;
    if (autoRotate_) {
        modelRotationDegrees_.y = std::fmod(modelRotationDegrees_.y + 25.0f * deltaTime, 360.0f);
    }
    if (animationEnabled_ && model_ != nullptr && model_->hasSkinning()) {
        if (animationFrameStep_ > 0.0f) {
            animationTimeSeconds_ = static_cast<float>(animationDemoFrame_++) * animationFrameStep_;
        } else if (animationPlaying_ && !animationTimeFixed_) {
            animationTimeSeconds_ += deltaTime * animationSpeed_;
        }
    }
    if (model_ != nullptr && model_->hasSkinning()) {
        model_->updateAnimation(animationEnabled_, animationClipIndex_, animationTimeSeconds_);
        model_->setSkinningDebugView(rendererSettings_.skinningDebugView);
    }
}

void Application::initializeWindow() {
    initializeMyRendererApplicationIdentity();
    glfwSetErrorCallback([](int code, const char* description) {
        std::cerr << "GLFW error " << code << ": " << description << '\n';
    });
    if (glfwInit() != GLFW_TRUE) {
        throw std::runtime_error("Failed to initialize GLFW");
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 0);
    const bool hiddenWindow =
        std::getenv("MYRENDERER_SMOKE_TEST") != nullptr || !pendingCpuPreviewExportPath_.empty() ||
        (benchmarkMode_ && !std::getenv("IRIS_BENCHMARK_VISIBLE_WINDOW")) || rasterSequenceMode_;
    // Configure icons and Shell identity before the taskbar sees the window.
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
#ifndef NDEBUG
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
#endif
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif

    int initialWindowWidth = 1440;
    int initialWindowHeight = 900;
    if (const char* width = std::getenv("MYRENDERER_EDITOR_WINDOW_WIDTH")) {
        initialWindowWidth = std::clamp(std::atoi(width), 1100, 7680);
    }
    if (const char* height = std::getenv("MYRENDERER_EDITOR_WINDOW_HEIGHT")) {
        initialWindowHeight = std::clamp(std::atoi(height), 680, 4320);
    }
    window_ = glfwCreateWindow(initialWindowWidth, initialWindowHeight, "Iris", nullptr, nullptr);
    if (window_ == nullptr) {
        glfwTerminate();
        throw std::runtime_error("Failed to create an OpenGL 3.3 window");
    }
    setMyRendererWindowIcon(window_);
    if (!hiddenWindow) {
        glfwShowWindow(window_);
    }
    glfwSetWindowUserPointer(window_, this);
    glfwSetDropCallback(window_, [](GLFWwindow* window, int count, const char** paths) {
        auto* application = static_cast<Application*>(glfwGetWindowUserPointer(window));
        if (application != nullptr) {
            application->queueDroppedFiles(count, paths);
        }
    });
    // Keep enough room for two usable side panels and a complete viewport toolbar.
    glfwSetWindowSizeLimits(window_, 1100, 680, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(vsync_ ? 1 : 0);

    const int version = gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress));
    if (version == 0) {
        throw std::runtime_error("Failed to load OpenGL functions through GLAD");
    }

    initializeOpenGlDebugOutput();

    gpuDescription_ = std::string(glString(GL_RENDERER)) + " | OpenGL " + glString(GL_VERSION);
    std::cout << "GPU: " << glString(GL_RENDERER) << '\n'
              << "Vendor: " << glString(GL_VENDOR) << '\n'
              << "OpenGL: " << glString(GL_VERSION) << '\n';

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
}

void Application::applyVsync(bool enabled) {
    vsync_ = enabled;
    if (window_ != nullptr) {
        glfwMakeContextCurrent(window_);
        glfwSwapInterval(vsync_ ? 1 : 0);
    }
}

void Application::initializeGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    const bool automatedRun = std::getenv("MYRENDERER_SMOKE_TEST") != nullptr || benchmarkMode_;
    // Hidden regression/benchmark windows must not overwrite the interactive layout.
    static const auto layoutFilename = iris::stateFile("editor.ini", "MyRenderer.editor.v2.ini").u8string();
    io.IniFilename = automatedRun ? nullptr : layoutFilename.c_str();

    EditorUi::initialize(io);
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.PopupRounding = 2.0f;
    style.FrameRounding = 2.0f;
    style.GrabRounding = 2.0f;
    style.TabRounding = 0.0f;
    style.ScrollbarRounding = 2.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;
    style.WindowPadding = ImVec2(7.0f, 6.0f);
    style.FramePadding = ImVec2(6.0f, 3.0f);
    style.ItemSpacing = ImVec2(6.0f, 5.0f);
    style.ItemInnerSpacing = ImVec2(5.0f, 4.0f);
    style.CellPadding = ImVec2(6.0f, 4.0f);
    style.IndentSpacing = 16.0f;
    style.ScrollbarSize = 13.0f;
    style.GrabMinSize = 8.0f;
    style.WindowMinSize = EditorUi::minimumDockedPanelSize;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = ImVec4(0.84f, 0.85f, 0.86f, 1.0f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.57f, 0.59f, 0.61f, 1.0f);
    colors[ImGuiCol_WindowBg] = ImVec4(0.18f, 0.19f, 0.20f, 1.0f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.16f, 0.17f, 0.18f, 1.0f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.18f, 0.19f, 0.20f, 0.99f);
    colors[ImGuiCol_Border] = ImVec4(0.10f, 0.11f, 0.12f, 1.0f);
    colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.22f, 0.23f, 0.24f, 1.0f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.28f, 0.29f, 0.30f, 1.0f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.32f, 0.34f, 0.36f, 1.0f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.15f, 0.16f, 0.17f, 1.0f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.22f, 0.23f, 0.24f, 1.0f);
    colors[ImGuiCol_MenuBarBg] = ImVec4(0.16f, 0.17f, 0.18f, 1.0f);
    colors[ImGuiCol_ScrollbarBg] = ImVec4(0.14f, 0.15f, 0.16f, 1.0f);
    colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.32f, 0.33f, 0.34f, 1.0f);
    colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.39f, 0.40f, 0.41f, 1.0f);
    colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.45f, 0.46f, 0.48f, 1.0f);
    colors[ImGuiCol_CheckMark] = ImVec4(0.36f, 0.58f, 0.78f, 1.0f);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.42f, 0.62f, 0.80f, 1.0f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.51f, 0.72f, 0.91f, 1.0f);
    colors[ImGuiCol_Button] = ImVec4(0.23f, 0.24f, 0.25f, 1.0f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.30f, 0.31f, 0.32f, 1.0f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.34f, 0.36f, 0.38f, 1.0f);
    colors[ImGuiCol_Header] = ImVec4(0.23f, 0.24f, 0.25f, 1.0f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.30f, 0.32f, 0.34f, 1.0f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.24f, 0.36f, 0.47f, 1.0f);
    colors[ImGuiCol_Separator] = ImVec4(0.12f, 0.13f, 0.14f, 1.0f);
    colors[ImGuiCol_SeparatorHovered] = ImVec4(0.34f, 0.50f, 0.65f, 1.0f);
    colors[ImGuiCol_SeparatorActive] = ImVec4(0.40f, 0.60f, 0.79f, 1.0f);
    colors[ImGuiCol_ResizeGrip] = ImVec4(0.38f, 0.56f, 0.71f, 0.18f);
    colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.38f, 0.56f, 0.71f, 0.55f);
    colors[ImGuiCol_ResizeGripActive] = ImVec4(0.38f, 0.56f, 0.71f, 0.85f);
    colors[ImGuiCol_Tab] = ImVec4(0.18f, 0.19f, 0.20f, 1.0f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.29f, 0.32f, 0.35f, 1.0f);
    colors[ImGuiCol_TabSelected] = ImVec4(0.24f, 0.25f, 0.26f, 1.0f);
    colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.39f, 0.59f, 0.78f, 1.0f);
    colors[ImGuiCol_DockingPreview] = ImVec4(0.39f, 0.59f, 0.78f, 0.65f);
    colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.14f, 0.15f, 0.16f, 1.0f);

    if (!ImGui_ImplGlfw_InitForOpenGL(window_, true)) {
        throw std::runtime_error("Failed to initialize the ImGui GLFW backend");
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330")) {
        throw std::runtime_error("Failed to initialize the ImGui OpenGL backend");
    }
    guiInitialized_ = true;
}

void Application::initializeRenderer() {
    auto shaderDirectory = sourceRoot_ / "shaders";

    renderer_ =
        std::make_unique<Renderer>(shaderDirectory / "basic.vert", shaderDirectory / "basic.frag");
    std::vector<TextureUploadWarning> warnings;
    groundModel_ = std::make_unique<GpuModel>(makeGroundPlaneData(), renderer_->textureCache(), warnings);
    glassBackdropModel_ =
        std::make_unique<GpuModel>(makeGlassCheckerboardData(), renderer_->textureCache(), warnings);
}

void Application::initializeImporters() {
    importers_.push_back(std::make_unique<ObjLoader>());
    importers_.push_back(std::make_unique<AssimpImporter>());
}

void Application::shutdown() {
    if (shutdownComplete_) {
        return;
    }
    shutdownComplete_ = true;

    if (pendingModelImport_.has_value()) {
        pendingModelImport_->future.wait();
        try {
            pendingModelImport_->future.get();
        } catch (...) {
        }
        pendingModelImport_.reset();
    }
    if (pendingThumbnail_.valid()) pendingThumbnail_.wait();

    if (window_ != nullptr) {
        glfwMakeContextCurrent(window_);
        for (const auto& entry : uploadedThumbnails_) {
            if (entry.second.texture != 0U) glDeleteTextures(1, &entry.second.texture);
        }
        uploadedThumbnails_.clear();
        if (editorIconTexture_ != 0U) {
            glDeleteTextures(1, &editorIconTexture_);
            editorIconTexture_ = 0U;
        }
        cpuExportTask_.cancel();
        cpuExportTask_.wait();
        cpuPreviewTask_.cancel();
        cpuPreviewTask_.wait();
        cpuPreviewProgress_.reset();
        if (cpuPreviewTexture_ != 0U) {
            glDeleteTextures(1, &cpuPreviewTexture_);
            cpuPreviewTexture_ = 0U;
        }
        scene_.clear();
        importedModels_.clear();
        pickingShader_.reset();
        model_.reset();
        groundModel_.reset();
        glassBackdropModel_.reset();
        renderer_.reset();
    }
    if (guiInitialized_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        guiInitialized_ = false;
    }
    if (window_ != nullptr) {
        clearMyRendererWindowIdentity(window_);
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    glfwTerminate();
}
