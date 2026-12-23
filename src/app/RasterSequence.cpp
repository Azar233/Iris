#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include "runtime/RasterFrameReport.h"
#include "runtime/BatchRuntime.h"
#include "scene/SceneCapabilities.h"
#include <fstream>
#include <iomanip>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

#include <glad/gl.h>
#include <GLFW/glfw3.h>

int Application::runRasterSequence(const RenderJob& job, const std::string& cancelEvent) {
    std::string validationError;
    if (!validateRenderJob(job, validationError) || !validateRenderJobAssets(job, validationError)) {
        std::cerr << validationError << '\n';
        return 65;
    }
#ifdef _WIN32
    struct EventHandle {
        HANDLE value{nullptr};
        ~EventHandle() {
            if (value) CloseHandle(value);
        }
    } cancellation;
    if (!cancelEvent.empty()) {
        const std::wstring name(cancelEvent.begin(), cancelEvent.end());
        cancellation.value = OpenEventW(SYNCHRONIZE, FALSE, name.c_str());
        if (!cancellation.value) {
            std::cerr << "Invalid Raster cancellation event\n";
            return 65;
        }
    }
    const auto cancelled = [&] {
        return cancellation.value && WaitForSingleObject(cancellation.value, 0) == WAIT_OBJECT_0;
    };
#else
    if (!cancelEvent.empty()) {
        std::cerr << "Cancellation events require Windows\n";
        return 65;
    }
    const auto cancelled = [] { return false; };
#endif
    if (cancelled()) return 130;
    if (job.renderer != "raster") {
        std::cerr << "raster-sequence requires a Render Job with renderer 'raster'\n";
        return 65;
    }
#ifndef IRIS_HAS_VULKAN
    if (job.rasterBackend == "vulkan") {
        std::cerr << "Vulkan backend unavailable; configure IRIS_ENABLE_VULKAN=ON\n";
        return 65;
    }
#endif
    capture::InputManifest inputManifest;
    SceneDocument authoredScene;
    std::string sceneError;
    if (!loadSceneDocument(job.scenePath, authoredScene, sceneError)) {
        std::cerr << "Raster Scene invalid: " << sceneError << '\n';
        return 66;
    }
    if (job.shaderSceneSequence || !validateCoreRendererSettings(authoredScene.renderer, sceneError)) {
        std::cerr << "Unsupported peripheral sequence: " << sceneError << '\n';
        return 66;
    }
    for (int frame = job.startFrame; frame <= job.endFrame; ++frame) {
        if (std::filesystem::exists(renderJobFramePath(job, frame, ".png")) ||
            std::filesystem::exists(renderJobFramePath(job, frame, "-report.json")) ||
            std::filesystem::exists(renderJobFramePath(job, frame, ".png.partial.png")) ||
            std::filesystem::exists(renderJobFramePath(job, frame, "-report.json.partial"))) {
            std::cerr << "Raster frame output already exists\n";
            return 73;
        }
    }

    if (!job.sourcePath.empty()) {
        inputManifest.record(job.sourcePath);
        if (!job.loadedSourceFingerprint.empty() &&
            capture::snapshot(job.sourcePath).fingerprint != job.loadedSourceFingerprint)
            throw std::runtime_error("Render Job changed since parsing");
    }
#ifdef _WIN32
    // The executable covers builtins/modules; non-system DLLs cover import/codec/runtime code.
    const HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (modules == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot snapshot capture binaries");
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    wchar_t windowsDirectory[32768]{};
    const auto windowsLength = GetWindowsDirectoryW(windowsDirectory, 32768);
    if (windowsLength == 0 || windowsLength >= 32768) {
        CloseHandle(modules);
        throw std::runtime_error("Cannot identify system runtime directory");
    }
    const auto systemRoot = lowercase(std::filesystem::path(windowsDirectory).generic_string()) + "/";
    if (!Module32FirstW(modules, &module)) {
        CloseHandle(modules);
        throw std::runtime_error("Cannot enumerate capture binaries");
    }
    {
        do {
            const std::filesystem::path binary(module.szExePath);
            if (lowercase(binary.generic_string()).find(systemRoot) != 0) inputManifest.record(binary);
        } while (Module32NextW(modules, &module));
    }
    CloseHandle(modules);
    inputManifest.runtimeBinariesCaptured = true;
#endif
    rasterSequenceMode_ = true;
    vsync_ = false;
    initializeWindow();
    initializeRenderer();
    initializeImporters();
    if (!openScene(job.scenePath)) {
        std::cerr << statusMessage_ << '\n';
        return 66;
    }

    std::string error;
    for (int frame = job.startFrame; frame <= job.endFrame; ++frame) {
        glfwPollEvents();
        if (glfwWindowShouldClose(window_) || cancelled()) return 130;

        CameraOrbitState frameCamera = camera_.orbitState();
        RendererSettings frameSettings = rendererSettings_;
        frameSettings.water.timeSeconds =
            static_cast<float>(frame - job.startFrame) / static_cast<float>(job.framesPerSecond);
        frameSettings.atmosphere.cloudDeterministic = job.rasterDeterminism;
        frameSettings.atmosphere.cloudTemporalEnabled = job.rasterTemporalAccumulation;
        frameSettings.temporalAaEnabled = job.rasterTemporalAccumulation;
        frameSettings.shaderHotReloadEnabled = false;
        Camera camera; // One frozen camera/time for all warmup samples of this output.
        camera.setOrbitState(frameCamera);
        const Scene& frameScene = scene_;

        inputManifest.validate();
        renderer_->invalidateTemporalHistory();
        const auto lights = frameScene.buildLocalLights();
        frameSettings.localLights.insert(frameSettings.localLights.end(), lights.begin(), lights.end());
        const auto frameItems = buildRenderItems();
        frameSettings.vulkanRaster = job.rasterBackend == "vulkan";
        for (int sample = 0; sample <= job.rasterWarmupFrames; ++sample) {
            renderer_->render(frameItems, camera, frameSettings, static_cast<int>(job.renderSettings.width),
                              static_cast<int>(job.renderSettings.height));
        }

        if (cancelled()) return 130;
        const auto output = renderJobFramePath(job, frame, ".png");
        const auto report = renderJobFramePath(job, frame, "-report.json");
        if (std::filesystem::exists(output) || std::filesystem::exists(report)) {
            std::cerr << "Raster frame output already exists: " << output << '\n';
            return 73;
        }
        std::filesystem::create_directories(output.parent_path());
        const auto partial = renderJobFramePath(job, frame, ".png.partial.png");
        const auto partialReport = renderJobFramePath(job, frame, "-report.json.partial");
        struct StagingGuard {
            std::filesystem::path png, report, publishedPng;
            bool complete{false};
            ~StagingGuard() {
                if (!complete) {
                    std::error_code ec;
                    std::filesystem::remove(png, ec);
                    std::filesystem::remove(report, ec);
                    if (!publishedPng.empty()) std::filesystem::remove(publishedPng, ec);
                }
            }
        } staging{partial, partialReport, {}, false};
        if (!renderer_->saveScreenshot(partial, error)) {
            std::cerr << "Raster frame " << frame << " failed: " << error << '\n';
            return 74;
        }
        if (!writeRasterFrameReport(partialReport, job, frame, frameSettings, gpuDescription_, error,
                                    &inputManifest, &authoredScene,
                                    frameSettings.vulkanRaster ? &renderer_->vulkanStatistics() : nullptr)) {
            std::cerr << "Raster report failed: " << error << '\n';
            return 74;
        }
        if (cancelled()) return 130;
        inputManifest.validate();
        std::filesystem::rename(partial, output); // Both staging writes succeeded.
        staging.publishedPng = output;
        std::filesystem::rename(partialReport, report);
        staging.complete = true;
        std::cout << "Raster frame " << frame << ": " << output.u8string() << '\n';
    }
    shutdown();
    return 0;
}
