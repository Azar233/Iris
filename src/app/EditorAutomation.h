#pragma once
#include "app/Application.h"
#include <cstdlib>
#include <fstream>

// Per-run state for scripted input, acceptance checks and benchmark sampling.
struct Application::Automation {
    Automation(Application& owner, std::chrono::steady_clock::time_point startup);
    void beginFrame();
    void scheduleRecovery();
    void beforeGui();
    void injectInput();
    void updateLightStream();
    void checkLightStream();
    void capturePresentation(const Camera& previewCamera, const RendererSettings& previewSettings);
    void capture(int framebufferWidth, int framebufferHeight);
    void endFrame(double cpuFrameStart, double measuredCpuTime);
    int finish();

  private:
    void applyBenchmarkOverrides();
    void recordBenchmark(double cpuFrameStart, double measuredCpuTime);

    Application& app;
    const char* lightStreamPath = std::getenv("IRIS_LIGHT_STREAM_REPORT");
    struct {
        double start{-1}, frameStart{};
        int tick{};
        std::map<std::uint64_t, int> inputs;
        std::ofstream report;
    } lightStream;
    bool presentationSnapshotCaptured = false;
    const std::chrono::steady_clock::time_point benchmarkStartup;
    const bool benchmarkTransitions = std::getenv("IRIS_BENCHMARK_TRANSITIONS") != nullptr;
    const bool benchmarkTrace = benchmarkTransitions || std::getenv("IRIS_BENCHMARK_FRAME_TRACE") != nullptr;
    const char* recoveryModelValue = std::getenv("MYRENDERER_RECOVERY_TEST");
    const std::filesystem::path recoveryModel =
        recoveryModelValue == nullptr ? std::filesystem::path{} : std::filesystem::path(recoveryModelValue);
    bool recoveryScheduled = recoveryModel.empty();

    const bool cpuPreviewSmoke = std::getenv("MYRENDERER_SMOKE_TEST") != nullptr &&
                                 app.editorSession_.backend() == EditorRenderBackend::CpuPathTraced;
    const bool thumbnailAcceptance = std::getenv("MYRENDERER_ASSET_THUMBNAIL_ACCEPTANCE") != nullptr;
    const char* lightAcceptanceDirectory = std::getenv("MYRENDERER_LIGHT_ENTITY_TEST");
    bool lightAcceptanceDone = false, lightAcceptancePassed = true;
    const bool bufferAcceptance = std::getenv("MYRENDERER_BUFFER_PREVIEW_ACCEPTANCE") != nullptr;
    int bufferAcceptancePhase = 0;
    bool bufferAcceptancePassed = true;
    const bool lightUiInteraction = std::getenv("MYRENDERER_LIGHT_UI_INTERACTION") != nullptr;
    const bool renderdocCaptureRequested = std::getenv("MYRENDERER_RENDERDOC_CAPTURE") != nullptr;
    bool renderdocCaptureTriggered = false;
    int transformStep = std::getenv("IRIS_TRANSFORM_TEST") ? 0 : -1;
    int smokeTestFrames = std::getenv("MYRENDERER_SMOKE_TEST") == nullptr ? -1 : (lightUiInteraction ? 16 : 5);

    const std::chrono::steady_clock::time_point cpuPreviewSmokeDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const std::chrono::steady_clock::time_point thumbnailDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const std::chrono::steady_clock::time_point gpuScreenshotDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    bool thumbnailLayoutChecked = false;
    bool thumbnailLayoutPassed = true;

    bool gpuViewportActive = false;
    bool thumbnailReady = false;
    std::filesystem::path benchmarkOriginalScene;
    CameraOrbitState benchmarkOriginalCamera;
    glm::vec3 benchmarkOriginalLight{}, benchmarkTranslation{};
    int benchmarkOriginalWidth{}, benchmarkOriginalHeight{};
    const char* alternate = std::getenv("IRIS_BENCHMARK_ALTERNATE_SCENE");
    SceneEntityId benchmarkEntity = invalidSceneEntityId;
    double benchmarkCameraInputSeconds = 0;
    std::string benchmarkPhase = "static";
    double benchmarkSceneLoadMilliseconds = 0, benchmarkGenerationStart = 0;
    std::uint64_t benchmarkLastGeneration = 0;
};
