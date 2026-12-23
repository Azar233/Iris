#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include "app/EditorDomain.h"
#include "asset/BuiltinModels.h"
#include <cctype>
#include <cstring>

std::string Application::lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return value;
}

void Application::configureStartup() {
    // Retired automation inputs must not silently produce a different core image.
    for (const char* feature : {"MYRENDERER_PRISM_DEMO", "MYRENDERER_STYLIZED", "MYRENDERER_ATMOSPHERE",
                                "MYRENDERER_WATER", "MYRENDERER_CAUSTICS"}) {
        if (const char* requested = std::getenv(feature); requested && std::atoi(requested) != 0)
            throw std::runtime_error(std::string("Removed peripheral input: ") + feature);
    }
    if (std::getenv("MYRENDERER_PRISM_REEL_DIR"))
        throw std::runtime_error("Spectral prism reel workflow has been removed");

    benchmarkMode_ = std::getenv("MYRENDERER_BENCHMARK_FRAMES") != nullptr ||
                     std::getenv("MYRENDERER_BENCHMARK_OUTPUT") != nullptr;
    if (benchmarkMode_) {
        vsync_ = false;
        if (const char* value = std::getenv("MYRENDERER_BENCHMARK_FRAMES")) {
            benchmarkMeasurementFrames_ =
                std::max(std::atoi(value), std::getenv("IRIS_BENCHMARK_TRANSITIONS") ? 18 : 30);
        }
        if (const char* value = std::getenv("MYRENDERER_BENCHMARK_WARMUP")) {
            benchmarkWarmupFrames_ = std::max(std::atoi(value), 4);
        }
        benchmarkOutputPath_ = std::getenv("MYRENDERER_BENCHMARK_OUTPUT") == nullptr
                                   ? sourceRoot_ / ".local" / "benchmarks" / "renderer.json"
                                   : std::filesystem::absolute(std::getenv("MYRENDERER_BENCHMARK_OUTPUT"));
        if (std::getenv("IRIS_BENCHMARK_TRANSITIONS")) {
            benchmarkWarmupFrames_ = 0;
            benchmarkMeasurementFrames_ = 18;
        }
    }

    if (const char* value = std::getenv("MYRENDERER_RENDER_WIDTH")) {
        renderWidthOverride_ = std::clamp(std::atoi(value), 64, 7680);
    } else if (benchmarkMode_ && !std::getenv("IRIS_BENCHMARK_NATIVE_VIEWPORT")) {
        renderWidthOverride_ = 1920;
    }
    if (const char* value = std::getenv("MYRENDERER_RENDER_HEIGHT")) {
        renderHeightOverride_ = std::clamp(std::atoi(value), 64, 4320);
    } else if (benchmarkMode_ && !std::getenv("IRIS_BENCHMARK_NATIVE_VIEWPORT")) {
        renderHeightOverride_ = 1080;
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW")) {
        editorSession_.requestBackend(std::atoi(value) != 0 ? EditorRenderBackend::CpuPathTraced
                                                            : EditorRenderBackend::Raster);
    }
    if (std::getenv("IRIS_VULKAN_PATH_TRACER")) editorSession_.requestBackend(EditorRenderBackend::GpuPathTraced);
    if (std::getenv("IRIS_VULKAN_RASTER")) editorSession_.requestBackend(EditorRenderBackend::VulkanRaster);
    auto startupCpuSettings = cpuPreviewSettings();
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_SCALE")) {
        startupCpuSettings.scaleMode = std::clamp(std::atoi(value), 0, 3);
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_SPP")) {
        startupCpuSettings.samplesPerPixel = std::clamp(std::atoi(value), 1, 4096);
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_DEPTH")) {
        startupCpuSettings.maxDepth = std::clamp(std::atoi(value), 1, 32);
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_SEED")) {
        startupCpuSettings.seed = std::max(std::atoi(value), 0);
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_AOV")) {
        startupCpuSettings.output = std::clamp(std::atoi(value), 0, 7);
    }
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_POWER_LIGHTS"))
        startupCpuSettings.powerWeightedLights = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_VNDF"))
        startupCpuSettings.ggxVndf = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_DENOISE"))
        startupCpuSettings.denoise = std::atoi(value) != 0;
    EditorCommand startupCpuCommand{EditorCommandType::SetCpuPreviewSettings};
    startupCpuCommand.cpuPreview = startupCpuSettings;
    editorSession_.request(std::move(startupCpuCommand));
    if (const char* value = std::getenv("MYRENDERER_CPU_PREVIEW_EXPORT"))
        pendingCpuPreviewExportPath_ = std::filesystem::absolute(value).lexically_normal();
}

bool Application::loadStartupScene(const std::filesystem::path& initialModel) {
    constexpr std::array explicitStartupModes{"MYRENDERER_SCENE_DEMO",      "MYRENDERER_SCENE_FOUNDATION_DEMO",
                                              "MYRENDERER_ANIMATION_DEMO",  "MYRENDERER_PRISM_DEMO",
                                              "MYRENDERER_GLASS3_DEMO",     "MYRENDERER_LIGHT_STRESS",
                                              "MYRENDERER_INSTANCE_STRESS", "MYRENDERER_STYLIZED",
                                              "MYRENDERER_ATMOSPHERE",      "MYRENDERER_CPU_PREVIEW",
                                              "IRIS_VULKAN_RASTER",         "IRIS_VULKAN_PATH_TRACER"};
    const bool starterWorkspace = initialModel.empty() && !benchmarkMode_ &&
                                  std::none_of(explicitStartupModes.begin(), explicitStartupModes.end(),
                                               [](const char* name) { return std::getenv(name) != nullptr; });
    if (starterWorkspace) {
        rendererSettings_ = EditorDomain::basicWorkspaceRenderSettings();
        showGroundPlane_ = false;
    }
    if (const char* msaa = std::getenv("MYRENDERER_MSAA")) {
        rendererSettings_.msaaSamples = std::atoi(msaa) <= 1 ? 1 : 4;
    }
    if (const char* value = std::getenv("MYRENDERER_RENDER_PATH")) {
        rendererSettings_.renderPath = std::atoi(value) == 0 ? RenderPath::Forward : RenderPath::Deferred;
    }
    if (const char* value = std::getenv("MYRENDERER_GBUFFER_DEBUG")) {
        rendererSettings_.gBufferDebugView = static_cast<GBufferDebugView>(std::clamp(std::atoi(value), 0, 5));
    }
    if (const char* value = std::getenv("MYRENDERER_SSAO")) {
        rendererSettings_.ssaoEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_SSAO_RADIUS")) {
        rendererSettings_.ssaoRadius = std::clamp(std::strtof(value, nullptr), 0.05f, 2.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_SSAO_BIAS")) {
        rendererSettings_.ssaoBias = std::clamp(std::strtof(value, nullptr), 0.0f, 0.15f);
    }
    if (const char* value = std::getenv("MYRENDERER_SSAO_STRENGTH")) {
        rendererSettings_.ssaoStrength = std::clamp(std::strtof(value, nullptr), 0.1f, 3.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_TAA")) {
        rendererSettings_.temporalAaEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_TAA_HISTORY_WEIGHT")) {
        rendererSettings_.temporalHistoryWeight = std::clamp(std::strtof(value, nullptr), 0.0f, 0.98f);
    }
    if (const char* value = std::getenv("MYRENDERER_TAA_DEBUG")) {
        rendererSettings_.temporalDebugView = std::clamp(std::atoi(value), 0, 2);
    }
    if (const char* value = std::getenv("MYRENDERER_TAA_MOTION_DEMO")) {
        temporalMotionDemoEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_CAMERA_HEIGHT_DEMO_STEP")) {
        cameraHeightDemoStep_ = std::clamp(std::strtof(value, nullptr), -10.0f, 10.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_OBJECT_MOTION_DEMO")) {
        objectMotionDemoEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_SCENE_FOUNDATION_DEMO")) {
        sceneFoundationDemoEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION_DEMO")) {
        animationDemoEnabled_ = std::atoi(value) != 0;
        animationEnabled_ = animationDemoEnabled_;
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION")) {
        animationEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION_TIME")) {
        animationTimeSeconds_ = std::max(std::strtof(value, nullptr), 0.0f);
        animationTimeFixed_ = true;
        animationPlaying_ = false;
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION_FRAME_STEP")) {
        animationFrameStep_ = std::max(std::strtof(value, nullptr), 0.0f);
        animationPlaying_ = animationFrameStep_ > 0.0f;
        animationTimeFixed_ = false;
    }
    if (const char* value = std::getenv("MYRENDERER_SKIN_DEBUG")) {
        rendererSettings_.skinningDebugView = std::clamp(std::atoi(value), 0, 2);
    }
    if (const char* value = std::getenv("MYRENDERER_PBR")) rendererSettings_.pbrEnabled = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_IBL")) rendererSettings_.iblEnabled = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_SHADOWS"))
        rendererSettings_.shadowsEnabled = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_BLOOM")) rendererSettings_.bloom = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_GRID")) rendererSettings_.showGrid = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_AXES")) rendererSettings_.showAxes = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_GROUND")) showGroundPlane_ = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_TRANSMISSION"))
        rendererSettings_.transmissionEnabled = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_REFRACTION_SCALE")) {
        rendererSettings_.refractionScale = std::clamp(std::strtof(value, nullptr), 0.0f, 0.8f);
    }
    if (const char* value = std::getenv("MYRENDERER_REFRACTION_STEPS")) {
        rendererSettings_.refractionSteps = std::clamp(std::atoi(value), 4, 32);
    }
    if (const char* value = std::getenv("MYRENDERER_VOLUME_THICKNESS_SCALE")) {
        rendererSettings_.volumeThicknessScale = std::clamp(std::strtof(value, nullptr), 0.0f, 4.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_GEOMETRIC_THICKNESS")) {
        rendererSettings_.geometricThicknessEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_TWO_INTERFACE_REFRACTION")) {
        rendererSettings_.twoInterfaceRefractionEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_DISPERSION")) {
        rendererSettings_.dispersionStrength = std::clamp(std::strtof(value, nullptr), 0.0f, 2.5f);
    }
    if (const char* value = std::getenv("MYRENDERER_DISPERSION_ENABLED")) {
        rendererSettings_.dispersionEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_IOR")) {
        rendererSettings_.indexOfRefractionOverride = std::clamp(std::strtof(value, nullptr), 1.0f, 3.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_GLASS_PRESET")) {
        volumeGlassPreset_ = static_cast<VolumeGlassPreset>(std::clamp(std::atoi(value), 0, 3));
    }
    if (const char* value = std::getenv("MYRENDERER_GLASS_DEBUG")) {
        rendererSettings_.glassDebugView = static_cast<GlassDebugView>(std::clamp(std::atoi(value), 0, 12));
    }

    if (const char* value = std::getenv("MYRENDERER_TRANSMISSION_SHADOWS")) {
        rendererSettings_.coloredTransmissionShadowsEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_GLASS3_DEMO")) {
        glassCausticsDemoEnabled_ = std::atoi(value) != 0;
        if (glassCausticsDemoEnabled_ && std::getenv("MYRENDERER_GLASS_PRESET") == nullptr) {
            volumeGlassPreset_ = VolumeGlassPreset::Crystal;
        }
    }
    if (const char* value = std::getenv("MYRENDERER_SCENE_DEMO")) showComparisonObject_ = std::atoi(value) != 0;
    if (const char* value = std::getenv("MYRENDERER_LIGHT_STRESS")) {
        lightStressDemoEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_INSTANCE_STRESS")) {
        instanceStressDemoEnabled_ = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_INSTANCE_OPTIMIZATION")) {
        rendererSettings_.instanceOptimizationEnabled = std::atoi(value) != 0;
    } else if (instanceStressDemoEnabled_) {
        rendererSettings_.instanceOptimizationEnabled = true;
    }
    if (const char* value = std::getenv("MYRENDERER_FRUSTUM_CULLING")) {
        rendererSettings_.frustumCullingEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_LOD")) {
        rendererSettings_.lodSelectionEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_LOCAL_LIGHT_TIER")) {
        localLightTierIndex_ = std::clamp(std::atoi(value), 0, 2);
    }

    if (instanceStressDemoEnabled_ && !glassCausticsDemoEnabled_) {
        activateInstanceStressPreset(false);
    } else if (lightStressDemoEnabled_ && !glassCausticsDemoEnabled_) {
        activateLightStressPreset(false);
    }

    const bool initialSceneRequested =
        !initialModel.empty() && (lowercase(initialModel.extension().string()) == myRendererSceneExtension ||
                                  lowercase(initialModel.extension().string()) == ".shaderscene" ||
                                  lowercase(initialModel.extension().string()) == workspaceProjectExtension);
    bool initialSceneLoaded = false;
    if (initialSceneRequested) {
        initialSceneLoaded = openScene(initialModel);
    }
    std::filesystem::path modelToLoad = initialSceneRequested ? std::filesystem::path{} : initialModel;
    if (modelToLoad.empty() && !initialSceneRequested) {
        const auto defaultModel =
            animationDemoEnabled_
                ? sourceRoot_ / "assets" / "models" / "skinning_test.gltf"
                : (glassCausticsDemoEnabled_
                       ? sourceRoot_ / "assets" / "models" / "glass_volume_sphere.gltf"
                       : (instanceStressDemoEnabled_ ? sourceRoot_ / "assets" / "models" / "sphere.obj"
                                                     : sourceRoot_ / "assets" / "models" / "cube.obj"));
        modelToLoad = std::filesystem::exists(defaultModel)
                          ? defaultModel
                          : (availableModels_.empty() ? std::filesystem::path{} : availableModels_.front());
    }
    if (initialSceneLoaded) {
        // openScene already populated the status and the complete scene session.
    } else if (!modelToLoad.empty()) {
        loadModel(modelToLoad);
    } else if (!initialSceneRequested) {
        statusMessage_ = "No supported model was found in assets/models";
    }
    return starterWorkspace && pendingModelImport_.has_value();
}

void Application::configureCapture() {
    // Scene loading replaces RendererSettings, so automation overrides that describe
    // scene lighting must be applied after the authored scene is in place.

    if (const char* value = std::getenv("MYRENDERER_SUN_ELEVATION")) {
        rendererSettings_.atmosphere.sunElevationDegrees = std::clamp(std::strtof(value, nullptr), -10.0f, 90.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_SUN_AZIMUTH")) {
        rendererSettings_.atmosphere.sunAzimuthDegrees = std::clamp(std::strtof(value, nullptr), 0.0f, 360.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_SKY_TURBIDITY")) {
        rendererSettings_.atmosphere.turbidity = std::clamp(std::strtof(value, nullptr), 0.0f, 10.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_SKY_INTENSITY")) {
        rendererSettings_.atmosphere.skyIntensity = std::clamp(std::strtof(value, nullptr), 0.0f, 20.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_ENVIRONMENT_INTENSITY")) {
        rendererSettings_.environmentIntensity = std::clamp(std::strtof(value, nullptr), 0.0f, 4.0f);
    }

    if (const char* value = std::getenv("MYRENDERER_SHADOW_CASCADES")) {
        rendererSettings_.shadowCascadeCount = std::clamp(std::atoi(value), 1, 4);
    }
    if (const char* value = std::getenv("MYRENDERER_SHADOW_SPLIT_LAMBDA")) {
        rendererSettings_.shadowCascadeSplitLambda = std::clamp(std::strtof(value, nullptr), 0.0f, 1.0f);
    }
    if (const char* value = std::getenv("MYRENDERER_SHADOW_CASCADE_DEBUG")) {
        rendererSettings_.shadowCascadeDebugView = std::atoi(value) != 0;
    }

    if (const char* value = std::getenv("MYRENDERER_TAA_DEBUG")) {
        rendererSettings_.temporalDebugView = std::clamp(std::atoi(value), 0, 2);
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION_TIME")) {
        animationTimeSeconds_ = std::max(std::strtof(value, nullptr), 0.0f);
        animationTimeFixed_ = true;
        animationPlaying_ = false;
    }
    if (const char* value = std::getenv("MYRENDERER_ANIMATION_FRAME_STEP")) {
        animationFrameStep_ = std::max(std::strtof(value, nullptr), 0.0f);
        animationEnabled_ = animationFrameStep_ > 0.0f;
        animationPlaying_ = animationFrameStep_ > 0.0f;
        animationTimeFixed_ = false;
    }

    if (const char* value = std::getenv("MYRENDERER_RENDER_PATH")) {
        rendererSettings_.renderPath = std::atoi(value) == 0 ? RenderPath::Forward : RenderPath::Deferred;
    }
    if (const char* value = std::getenv("MYRENDERER_MSAA")) {
        rendererSettings_.msaaSamples = std::atoi(value) <= 1 ? 1 : 4;
    }
    if (const char* value = std::getenv("MYRENDERER_TAA")) {
        rendererSettings_.temporalAaEnabled = std::atoi(value) != 0;
    }
    if (const char* value = std::getenv("MYRENDERER_HIDE_SELECTION_OUTLINE")) {
        hideSelectionOutlineForAutomation_ = std::atoi(value) != 0;
    }

    if (const char* value = std::getenv("MYRENDERER_REFERENCE_COMPARE_DIR")) {
        referenceComparisonMode_ = true;
        vsync_ = false;
        referenceComparisonDirectory_ = std::filesystem::absolute(value).lexically_normal();
        if (const char* samples = std::getenv("MYRENDERER_REFERENCE_SPP")) {
            referenceComparisonSamples_ = static_cast<std::uint32_t>(std::clamp(std::atoi(samples), 1, 4096));
        }
        if (const char* depth = std::getenv("MYRENDERER_REFERENCE_MAX_DEPTH")) {
            referenceComparisonMaxDepth_ = static_cast<std::uint32_t>(std::clamp(std::atoi(depth), 1, 64));
        }
        if (const char* seed = std::getenv("MYRENDERER_REFERENCE_SEED")) {
            referenceComparisonSeed_ = static_cast<std::uint32_t>(std::strtoul(seed, nullptr, 10));
        }
        if (const char* warmup = std::getenv("MYRENDERER_REFERENCE_WARMUP")) {
            referenceComparisonWarmupFrames_ = std::clamp(std::atoi(warmup), 1, 240);
        }
        // Keep display transforms shared but remove raster-only temporal and
        // screen-space decoration from the algorithm comparison.
        rendererSettings_.bloom = false;
        rendererSettings_.temporalAaEnabled = false;
        rendererSettings_.ssaoEnabled = false;
        rendererSettings_.showGrid = false;
        rendererSettings_.showAxes = false;
        rendererSettings_.gBufferDebugView = GBufferDebugView::Final;
        rendererSettings_.temporalDebugView = 0;
        selectedSceneEntity_ = invalidSceneEntityId;
    }

    if (const char* screenshotPath = std::getenv("MYRENDERER_SCREENSHOT")) {
        pendingScreenshotPath_ = std::filesystem::absolute(screenshotPath).lexically_normal();
        // Let newly uploaded materials and driver-specialized shader state settle
        // before recording an automated visual baseline.
        pendingScreenshotWarmupFrames_ = 2;
        if (const char* value = std::getenv("MYRENDERER_SCREENSHOT_WARMUP")) {
            pendingScreenshotWarmupFrames_ = std::clamp(std::atoi(value), 1, 240);
        }
    }
    if (const char* screenshotPath = std::getenv("MYRENDERER_EDITOR_SCREENSHOT")) {
        pendingEditorScreenshotPath_ = std::filesystem::absolute(screenshotPath).lexically_normal();
        pendingEditorScreenshotWarmupFrames_ = 2;
        if (const char* value = std::getenv("MYRENDERER_EDITOR_SCREENSHOT_WARMUP")) {
            pendingEditorScreenshotWarmupFrames_ = std::clamp(std::atoi(value), 1, 240);
        }
        if (const char* tab = std::getenv("MYRENDERER_EDITOR_SCREENSHOT_TAB")) {
            focusObjectTab_ = std::strcmp(tab, "object") == 0;
            expandAdvancedSettings_ = std::strcmp(tab, "renderer-plugins") == 0;
            focusRendererTab_ = std::strcmp(tab, "renderer") == 0 || expandAdvancedSettings_;
            focusBuffersTab_ = std::strcmp(tab, "buffers") == 0;
            focusAssetsTab_ = std::strcmp(tab, "assets") == 0;
            focusLogTab_ = std::strcmp(tab, "log") == 0;
        }
        if (const char* scroll = std::getenv("MYRENDERER_EDITOR_SCREENSHOT_SCROLL")) {
            pendingEditorScreenshotScroll_ = std::max(std::strtof(scroll, nullptr), 0.0f);
        }
        if (const char* folders = std::getenv("MYRENDERER_EDITOR_SCREENSHOT_FOLDERS")) {
            contentFoldersExpanded_ = std::strcmp(folders, "collapsed") != 0;
        }
    }
    if (const char* directory = std::getenv("MYRENDERER_BUFFER_EXPORT")) {
        pendingBufferExportDirectory_ = std::filesystem::absolute(directory).lexically_normal();
        focusBuffersTab_ = true;
    }
}
