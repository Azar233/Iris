#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "app/EditorAutomation.h"
#include <fstream>
#include <iomanip>
#include <sstream>

#include "IrisBuildIdentity.h"

namespace {
std::string rasterVisibilityJson(const Renderer& renderer) {
    std::ostringstream out;
    const auto write = [&](const RasterVisibilityStatistics& v) {
        out << "{\"submittedDraws\":" << v.submittedDraws << ",\"culledDraws\":" << v.culledDraws
            << ",\"submittedTriangles\":" << v.submittedTriangles << ",\"drawnTriangles\":" << v.drawnTriangles
            << '}';
    };
    out << "{\"shadowDepthReused\":" << (renderer.shadowDepthReused() ? "true" : "false") << ",\"main\":";
    write(renderer.rasterVisibility());
    out << ",\"cascades\":[";
    const auto& cascades = renderer.shadowVisibility();
    for (std::size_t i = 0; i < cascades.size(); ++i) {
        if (i) out << ',';
        write(cascades[i]);
    }
    out << "]}";
    return out.str();
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const std::size_t index =
        static_cast<std::size_t>(std::ceil(std::clamp(fraction, 0.0, 1.0) * static_cast<double>(values.size())));
    return values[std::min(index > 0U ? index - 1U : 0U, values.size() - 1U)];
}
} // namespace

void Application::Automation::applyBenchmarkOverrides() {
    if (const char* value = std::getenv("IRIS_BENCHMARK_SHADOWS"))
        app.rendererSettings_.shadowsEnabled = std::atoi(value) != 0;
    if (const char* value = std::getenv("IRIS_BENCHMARK_RAY_QUERY"))
        app.rendererSettings_.vulkanRayQueryShadows = std::atoi(value) != 0;
    if (const char* value = std::getenv("IRIS_BENCHMARK_PT_SPP"))
        app.rendererSettings_.gpuPathTracingSpp = std::clamp(std::atoi(value), 1, 65536);
}

void Application::Automation::beginFrame() {
    benchmarkCameraInputSeconds = 0;
    benchmarkSceneLoadMilliseconds = 0;
    if (app.benchmarkMode_ && benchmarkTransitions) {
        const auto frame = app.benchmarkRenderedFrames_;
        benchmarkPhase = "warm";
        if (frame == 0) benchmarkPhase = "cold";
        if (frame >= 2 && frame <= 4) {
            auto pose = benchmarkOriginalCamera;
            const float yawStep = std::getenv("IRIS_BENCHMARK_VISIBILITY_PATH") ? 35.0f : 2.0f;
            pose.yawDegrees += frame == 2 ? yawStep : frame == 3 ? -yawStep : 0.0f;
            app.camera_.setOrbitState(pose);
            benchmarkPhase = frame == 4 ? "camera-restore" : "camera-move";
        }
        if (frame == 6 || frame == 8) {
            app.renderWidthOverride_ = frame == 6 ? 800 : benchmarkOriginalWidth;
            app.renderHeightOverride_ = frame == 6 ? 450 : benchmarkOriginalHeight;
            benchmarkPhase = frame == 6 ? "resize-down" : "resize-restore";
        }
        if (frame == 10 || frame == 12) {
            auto* entity = app.scene_.find(benchmarkEntity);
            if (!entity) throw std::runtime_error("Transition benchmark lost its original entity");
            entity->transform.translation = benchmarkTranslation + glm::vec3(frame == 10 ? 0.2f : 0.0f, 0, 0);
            benchmarkPhase = frame == 10 ? "rigid-move" : "rigid-restore";
        }
        if (std::getenv("IRIS_BENCHMARK_VISIBILITY_PATH")) {
            if (frame == 5 || frame == 7)
                app.rendererSettings_.lightDirection =
                    frame == 5 ? glm::vec3(.6f, -.5f, -.3f) : benchmarkOriginalLight;
            if (auto* entity = app.scene_.find(benchmarkEntity)) {
                if (frame == 9 || frame == 11) entity->castsShadow = frame == 11;
                if (frame == 13) entity->visible = false;
            }
        }
        if (frame == 14 || frame == 16) {
            const auto loadStart = std::chrono::steady_clock::now();
            if (!app.openScene(frame == 14 ? std::filesystem::path(alternate) : benchmarkOriginalScene))
                throw std::runtime_error("Transition scene load failed: " + app.statusMessage_);
            app.processEditorCommands();
            applyBenchmarkOverrides();
            benchmarkSceneLoadMilliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadStart).count();
            benchmarkPhase = frame == 14 ? "scene-away" : "scene-return";
        }
    }
}

void Application::Automation::recordBenchmark(double cpuFrameStart, double measuredCpuTime) {
    if (app.benchmarkMode_ && (app.model_ != nullptr || app.loadedSceneDocument_) &&
        !app.pendingModelImport_.has_value()) {
        ++app.benchmarkRenderedFrames_;
        // Optional correctness evidence; kept out of measured frame timings.
        if (const char* directory = std::getenv("IRIS_BENCHMARK_FRAME_IMAGES")) {
            const auto folder = std::filesystem::u8path(directory);
            std::filesystem::create_directories(folder);
            std::string error;
            if (!app.renderer_->saveScreenshot(
                    folder / ("frame-" + std::to_string(app.benchmarkRenderedFrames_ - 1) + ".png"), error))
                throw std::runtime_error("Benchmark frame image: " + error);
        }
        if (app.benchmarkRenderedFrames_ == 1) {
            app.benchmarkStartupMilliseconds_ =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - benchmarkStartup)
                    .count();
            app.benchmarkFirstFrameMilliseconds_ = measuredCpuTime;
            app.benchmarkFirstFrameCpuPasses_ = app.renderer_->cpuPassTimings();
        }
        const bool freshGpuMeasurement =
            app.renderer_->gpuFrameMeasurementSerial() != app.lastBenchmarkGpuFrameSerial_;
        // Advance during warmup too: a completed PT must not reuse its final
        // warmup sample as a measured dispatch.
        app.lastBenchmarkGpuFrameSerial_ = app.renderer_->gpuFrameMeasurementSerial();
        const auto ptSamples = app.renderer_->gpuPathTracedSamples();
        const auto& frameStats = app.renderer_->vulkanStatistics();
        if (ptSamples && frameStats.backendGeneration != benchmarkLastGeneration) {
            benchmarkLastGeneration = frameStats.backendGeneration;
            benchmarkGenerationStart = cpuFrameStart;
        }
        if (ptSamples && *ptSamples >= static_cast<unsigned>(app.rendererSettings_.gpuPathTracingSpp) &&
            app.benchmarkPtTargetFromRunMilliseconds_ == 0) {
            app.benchmarkPtTargetFromRunMilliseconds_ =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - benchmarkStartup)
                    .count();
            app.benchmarkPtTargetGenerationMilliseconds_ = (glfwGetTime() - benchmarkGenerationStart) * 1000;
        }
        if (benchmarkTrace) {
            const bool vk = app.editorSession_.backend() == EditorRenderBackend::VulkanRaster || ptSamples;
            const auto pose = app.camera_.orbitState();
            std::ostringstream row;
            row << std::fixed << std::setprecision(6) << "{\"frame\":" << app.benchmarkRenderedFrames_ - 1
                << ",\"phase\":" << std::quoted(benchmarkPhase)
                << ",\"scene\":" << std::quoted(app.currentScenePath_.generic_u8string())
                << ",\"width\":" << app.renderer_->renderWidth() << ",\"height\":" << app.renderer_->renderHeight()
                << ",\"yaw\":" << pose.yawDegrees << ",\"entityX\":"
                << (app.scene_.find(benchmarkEntity) ? app.scene_.find(benchmarkEntity)->transform.translation.x
                                                     : 0)
                << ",\"cpuMs\":" << measuredCpuTime << ",\"sceneLoadMs\":" << benchmarkSceneLoadMilliseconds
                << ",\"frameStartSeconds\":" << cpuFrameStart
                << ",\"swapReturnedSeconds\":" << (cpuFrameStart + measuredCpuTime / 1000.0)
                << ",\"windowVisible\":" << (glfwGetWindowAttrib(app.window_, GLFW_VISIBLE) ? "true" : "false")
                << ",\"windowFocused\":" << (glfwGetWindowAttrib(app.window_, GLFW_FOCUSED) ? "true" : "false")
                << ",\"cameraInputSeconds\":" << benchmarkCameraInputSeconds
                << ",\"gpuTimingValid\":" << (freshGpuMeasurement ? "true" : "false")
                << ",\"gpuTimingSynchronous\":" << (vk && !std::getenv("IRIS_GPU_PT_ASYNC_TEST") ? "true" : "false")
                << ",\"gpuMs\":"
                << (freshGpuMeasurement ? app.renderer_->latestGpuFrameMeasurementMilliseconds() : 0)
                << ",\"completedSampleDispatches\":" << (ptSamples ? frameStats.completedSampleDispatches : 0)
                << ",\"spp\":" << (ptSamples ? *ptSamples : 0)
                << ",\"backendGeneration\":" << (vk ? frameStats.backendGeneration : 0)
                << ",\"backendInitialized\":" << (vk && frameStats.backendInitializedThisFrame ? "true" : "false")
                << ",\"initialBlasBuilds\":"
                << (ptSamples && frameStats.backendInitializedThisFrame ? frameStats.blasBuilds : 0)
                << ",\"initialTlasBuilds\":"
                << (ptSamples && frameStats.backendInitializedThisFrame ? frameStats.tlasBuilds : 0)
                << ",\"dispatchBlasBuilds\":" << (vk ? frameStats.dispatchBlasBuilds : 0)
                << ",\"dispatchTlasBuilds\":" << (vk ? frameStats.dispatchTlasBuilds : 0)
                << ",\"dispatchTlasUpdates\":" << (vk ? frameStats.dispatchTlasUpdates : 0)
                << ",\"asCpuMs\":" << (vk ? frameStats.accelerationCpuMilliseconds : 0)
                << ",\"asGpuMs\":" << (vk ? frameStats.accelerationGpuMilliseconds : 0)
                << ",\"readbackBytes\":" << (vk ? frameStats.readbackBytes : 0) << ",\"guideGpuMs\":"
                << (ptSamples && frameStats.displayUploads ? frameStats.guideGpuMilliseconds : 0)
                << ",\"temporalGpuMs\":"
                << (ptSamples && frameStats.displayUploads && app.rendererSettings_.gpuTemporalDenoise
                        ? frameStats.temporalGpuMilliseconds
                        : 0)
                << ",\"spatialGpuMs\":"
                << (ptSamples && frameStats.displayUploads && app.rendererSettings_.gpuSpatialDenoise
                        ? frameStats.spatialGpuMilliseconds
                        : 0)
                << ",\"temporalAccepted\":"
                << (ptSamples && frameStats.displayUploads ? frameStats.temporalAccepted : 0)
                << ",\"rawReadbackBytes\":" << (vk ? frameStats.rawReadbackBytes : 0)
                << ",\"rasterVisibility\":" << rasterVisibilityJson(*app.renderer_)
                << ",\"displayUploads\":" << (vk ? frameStats.displayUploads : 0)
                << ",\"inputGeneration\":" << (ptSamples ? frameStats.inputGeneration : 0)
                << ",\"previewGeneration\":" << (ptSamples ? frameStats.previewGeneration : 0)
                << ",\"previewInputSeconds\":" << (ptSamples ? frameStats.previewInputSeconds : 0)
                << ",\"previewSubmittedSeconds\":" << (ptSamples ? frameStats.previewSubmittedSeconds : 0)
                << ",\"guideCpuMs\":"
                << (ptSamples && frameStats.displayUploads ? frameStats.guideCpuMilliseconds : 0)
                << ",\"temporalCpuMs\":"
                << (ptSamples && frameStats.displayUploads ? frameStats.temporalCpuMilliseconds : 0)
                << ",\"spatialCpuMs\":"
                << (ptSamples && frameStats.displayUploads ? frameStats.spatialCpuMilliseconds : 0)
                << ",\"readbackMemoryType\":" << (vk ? frameStats.readbackMemoryType : 0)
                << ",\"readbackMemoryFlags\":" << (vk ? frameStats.readbackMemoryFlags : 0)
                << ",\"validationEnabled\":" << (vk && frameStats.validationEnabled ? "true" : "false")
                << ",\"validationWarnings\":" << (vk ? frameStats.validationWarnings : 0)
                << ",\"validationErrors\":" << (vk ? frameStats.validationErrors : 0) << ",\"cpuPasses\":{";
            const auto& passes = app.renderer_->cpuPassTimings();
            for (std::size_t i = 0; i < passes.size(); ++i)
                row << std::quoted(passes[i].first) << ":" << passes[i].second
                    << (i + 1 < passes.size() ? "," : "");
            row << "}}";
            app.benchmarkFrameTrace_.push_back(row.str());
        }
        if (app.benchmarkRenderedFrames_ > app.benchmarkWarmupFrames_) {
            app.benchmarkCpuFrameTimes_.push_back(measuredCpuTime);
            const bool gpuPt = app.editorSession_.backend() == EditorRenderBackend::GpuPathTraced;
            if (!gpuPt || freshGpuMeasurement ||
                (ptSamples && *ptSamples < static_cast<unsigned>(app.rendererSettings_.gpuPathTracingSpp)))
                app.benchmarkActiveCpuFrameTimes_.push_back(measuredCpuTime);
            else
                app.benchmarkCompletedCpuFrameTimes_.push_back(measuredCpuTime);
            if (freshGpuMeasurement) {
                app.benchmarkGpuFrameTimes_.push_back(app.renderer_->latestGpuFrameMeasurementMilliseconds());
            }
            if (app.renderer_->prismBeamMeasurementSerial() != app.lastBenchmarkBeamSerial_) {
                app.lastBenchmarkBeamSerial_ = app.renderer_->prismBeamMeasurementSerial();
                app.benchmarkBeamGpuTimes_.push_back(app.renderer_->latestPrismBeamMeasurementMilliseconds());
            }
            if (app.renderer_->causticsMeasurementSerial() != app.lastBenchmarkCausticsSerial_) {
                app.lastBenchmarkCausticsSerial_ = app.renderer_->causticsMeasurementSerial();
                app.benchmarkCausticsGpuTimes_.push_back(app.renderer_->latestCausticsMeasurementMilliseconds());
            }
            for (const GpuPassTiming& timing : app.renderer_->gpuPassTimings()) {
                std::size_t& lastSerial = app.lastBenchmarkPassSerials_[timing.name];
                if (timing.measurementSerial == lastSerial) continue;
                lastSerial = timing.measurementSerial;
                app.benchmarkPassGpuTimes_[timing.name].push_back(timing.latestMilliseconds);
            }
            for (const auto& [name, milliseconds] : app.renderer_->cpuPassTimings()) {
                app.benchmarkPassCpuTimes_[name].push_back(milliseconds);
            }
            if ((app.editorSession_.backend() == EditorRenderBackend::VulkanRaster || gpuPt) &&
                (!gpuPt || freshGpuMeasurement)) {
                const auto& s = app.renderer_->vulkanStatistics();
                const auto count = [&](const char* name, double value) {
                    app.benchmarkVulkanCounters_[name].push_back(value);
                };
                count("hostUploadBytes", static_cast<double>(s.hostUploadBytes));
                count("readbackBytes", static_cast<double>(s.readbackBytes));
                count("rawReadbackBytes", static_cast<double>(s.rawReadbackBytes));
                count("previewReadbackBytes", static_cast<double>(s.previewReadbackBytes));
                count("previewDispatches", s.previewDispatches);
                count("displayUploads", s.displayUploads);
                count("fileContentCacheBytes", static_cast<double>(s.fileContentCacheBytes));
                count("meshContentCacheBytes", static_cast<double>(s.meshContentCacheBytes));
                count("meshContentReadBytes", static_cast<double>(s.meshContentReadBytes));
                count("meshContentHashBytes", static_cast<double>(s.meshContentHashBytes));
                count("meshContentCacheHits", static_cast<double>(s.meshContentCacheHits));
                count("fileContentReadBytes", static_cast<double>(s.fileContentReadBytes));
                count("fileContentHashBytes", static_cast<double>(s.fileContentHashBytes));
                count("pipelineCreations", s.pipelineCreations);
                count("textureDecodes", s.textureDecodes);
                count("textureUploads", s.textureUploads);
                count("triangles", s.triangles);
                count("draws", s.draws);
                count("allocatedBytes", static_cast<double>(s.allocatedBytes));
                count("deviceLocalBytes", static_cast<double>(s.deviceLocalBytes));
                if (gpuPt) {
                    const double guide =
                        (app.rendererSettings_.gpuTemporalDenoise || app.rendererSettings_.gpuSpatialDenoise)
                            ? s.guideGpuMilliseconds
                            : 0;
                    const double temporal =
                        app.rendererSettings_.gpuTemporalDenoise ? s.temporalGpuMilliseconds : 0;
                    const double spatial = app.rendererSettings_.gpuSpatialDenoise ? s.spatialGpuMilliseconds : 0;
                    count("guideGpuMs", guide);
                    count("temporalGpuMs", temporal);
                    count("spatialGpuMs", spatial);
                    // Sum the disjoint Vulkan intervals; excludes GL/UI/present.
                    count("gpuActivePassMs", s.completedSampleGpuMilliseconds);
                }
                count("blasBuilds", s.blasBuilds);
                count("tlasBuilds", s.tlasBuilds);
                count("tlasUpdates", s.tlasUpdates);
                count("dispatchBlasBuilds", s.dispatchBlasBuilds);
                count("dispatchTlasBuilds", s.dispatchTlasBuilds);
                count("dispatchTlasUpdates", s.dispatchTlasUpdates);
                count("readbackMemoryType", s.readbackMemoryType);
                count("readbackMemoryFlags", s.readbackMemoryFlags);
            }
        }
        if (app.benchmarkRenderedFrames_ >= app.benchmarkWarmupFrames_ + app.benchmarkMeasurementFrames_) {
            app.writeRendererBenchmarkReport();
            glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
        }
    }
}

void Application::writeRendererBenchmarkReport() {
    if (benchmarkOutputPath_.empty() || renderer_ == nullptr) return;

    if (!benchmarkOutputPath_.parent_path().empty()) {
        std::filesystem::create_directories(benchmarkOutputPath_.parent_path());
    }
    std::ofstream report(benchmarkOutputPath_);
    if (!report) {
        std::cerr << "Cannot write benchmark report: " << benchmarkOutputPath_ << '\n';
        return;
    }
    const std::size_t geometryMemoryBytes =
        loadedVertexCount_ * sizeof(Vertex) + loadedTriangleCount_ * 3U * sizeof(std::uint32_t);
    const double gpuFrameP50 = percentile(benchmarkGpuFrameTimes_, 0.50);
    const bool gpuPt = editorSession_.backend() == EditorRenderBackend::GpuPathTraced;
    const bool vulkan = gpuPt || editorSession_.backend() == EditorRenderBackend::VulkanRaster;
    const auto orbit = camera_.orbitState();
    double activeCpuTotal = 0;
    for (const auto sample : benchmarkActiveCpuFrameTimes_) activeCpuTotal += sample;
    const std::size_t opaqueTrafficBytes = renderer_->estimatedOpaqueTrafficBytesPerFrame();
    const double estimatedOpaqueTrafficGiBPerSecond =
        gpuFrameP50 > 0.0
            ? (static_cast<double>(opaqueTrafficBytes) / (1024.0 * 1024.0 * 1024.0)) / (gpuFrameP50 / 1000.0)
            : 0.0;
    const std::size_t spotLightCount = static_cast<std::size_t>(
        std::count_if(rendererSettings_.localLights.begin(), rendererSettings_.localLights.end(),
                      [](const LocalLight& light) { return light.type == LocalLightType::Spot; }));
    report << std::fixed << std::setprecision(6) << "{\n"
           << "  \"schemaVersion\": 1,\n"
           << "  \"benchmarkProtocolVersion\": 2,\n"
           << "  \"buildId\": " << std::quoted(MYRENDERER_BUILD_ID) << ",\n"
           << "  \"scene\": " << std::quoted(currentScenePath_.generic_u8string()) << ",\n"
           << "  \"backend\": "
           << std::quoted(gpuPt    ? "gpu-path-traced"
                          : vulkan ? "vulkan-raster"
                                   : "raster")
           << ",\n"
           << "  \"vsync\": " << (vsync_ ? "true" : "false") << ",\n"
           << "  \"windowVisible\": " << (glfwGetWindowAttrib(window_, GLFW_VISIBLE) ? "true" : "false") << ",\n"
           << "  \"windowFocused\": " << (glfwGetWindowAttrib(window_, GLFW_FOCUSED) ? "true" : "false") << ",\n"
           << "  \"vulkanPresentMode\": "
           << std::quoted(vulkan ? renderer_->vulkanStatistics().presentMode : "not-applicable") << ",\n"
           << "  \"validationEnabled\": "
           << (vulkan && renderer_->vulkanStatistics().validationEnabled ? "true" : "false") << ",\n"
           << "  \"synchronizationValidation\": "
           << (vulkan && renderer_->vulkanStatistics().synchronizationValidation ? "true" : "false") << ",\n"
           << "  \"shadowsEnabled\": " << (rendererSettings_.shadowsEnabled ? "true" : "false") << ",\n"
           << "  \"rayQueryShadows\": "
           << (vulkan && renderer_->vulkanStatistics().rayQueryShadows ? "true" : "false") << ",\n"
           << "  \"warmupFrames\": " << benchmarkWarmupFrames_ << ",\n"
           << "  \"measurementFrames\": " << benchmarkMeasurementFrames_ << ",\n"
           << "  \"requestedWidth\": " << renderWidthOverride_ << ",\n"
           << "  \"requestedHeight\": " << renderHeightOverride_ << ",\n"
           << "  \"cameraOrbit\": {\"target\": [" << orbit.target.x << "," << orbit.target.y << ","
           << orbit.target.z << "], \"yawDegrees\": " << orbit.yawDegrees
           << ", \"pitchDegrees\": " << orbit.pitchDegrees << ", \"distance\": " << orbit.distance
           << ", \"fieldOfViewDegrees\": " << orbit.fieldOfViewDegrees << "},\n"
           << "  \"runToFirstFrameMs\": " << benchmarkStartupMilliseconds_ << ",\n"
           << "  \"firstFrameCpuMs\": " << benchmarkFirstFrameMilliseconds_ << ",\n"
           << "  \"ptTargetSpp\": " << rendererSettings_.gpuPathTracingSpp << ",\n"
           << "  \"ptDepth\": " << rendererSettings_.gpuPathTracingDepth << ",\n"
           << "  \"ptSeed\": " << rendererSettings_.gpuPathTracingSeed << ",\n"
           << "  \"ptCompletedSpp\": " << (renderer_->gpuPathTracedSamples().value_or(0)) << ",\n"
           << "  \"ptPreviewDispatches\": " << renderer_->vulkanStatistics().previewDispatches << ",\n"
           << "  \"ptRawReadbackBytes\": " << renderer_->vulkanStatistics().rawReadbackBytes << ",\n"
           << "  \"ptDisplayUploadsFinal\": " << renderer_->vulkanStatistics().displayUploads << ",\n"
           << "  \"ptAsynchronousPreview\": " << (std::getenv("IRIS_GPU_PT_ASYNC_TEST") ? "true" : "false") << ",\n"
           << "  \"ptTargetReachedFromRunMs\": " << benchmarkPtTargetFromRunMilliseconds_ << ",\n"
           << "  \"ptTargetReachedGenerationMs\": " << benchmarkPtTargetGenerationMilliseconds_ << ",\n"
           << "  \"gpuTimingValid\": " << (!benchmarkGpuFrameTimes_.empty() ? "true" : "false") << ",\n"
           << "  \"activeCpuFrameP50Ms\": " << percentile(benchmarkActiveCpuFrameTimes_, 0.50) << ",\n"
           << "  \"activeCpuFrameP95Ms\": " << percentile(benchmarkActiveCpuFrameTimes_, 0.95) << ",\n"
           << "  \"activeCpuFrameMeasurements\": " << benchmarkActiveCpuFrameTimes_.size() << ",\n"
           << "  \"activeSppPerSecond\": "
           << (gpuPt && activeCpuTotal > 0 ? 1000 * benchmarkGpuFrameTimes_.size() / activeCpuTotal : 0) << ",\n"
           << "  \"completedCpuFrameP50Ms\": " << percentile(benchmarkCompletedCpuFrameTimes_, 0.50) << ",\n"
           << "  \"completedCpuFrameP95Ms\": " << percentile(benchmarkCompletedCpuFrameTimes_, 0.95) << ",\n"
           << "  \"completedCpuFrameMeasurements\": " << benchmarkCompletedCpuFrameTimes_.size() << ",\n"
           << "  \"gpu\": " << std::quoted(gpuDescription_) << ",\n"
           << "  \"animationTimeSeconds\": " << animationTimeSeconds_ << ",\n"
           << "  \"animationTimeFixed\": " << (animationTimeFixed_ ? "true" : "false") << ",\n"
           << "  \"cloudHeightLighting\": " << (rendererSettings_.atmosphere.cloudHeightLighting ? "true" : "false")
           << ",\n"
           << "  \"cloudShapeBlend\": " << rendererSettings_.atmosphere.cloudShapeBlend << ",\n"
           << "  \"waterSurfaceOptics\": " << (renderer_->renderedWaterSettings().surfaceOptics ? "true" : "false")
           << ",\n"
           << "  \"waterEnabled\": " << (renderer_->renderedWaterSettings().enabled ? "true" : "false") << ",\n"
           << "  \"cameraHeight\": " << camera_.position().y << ",\n"
           << "  \"width\": " << renderer_->renderWidth() << ",\n"
           << "  \"height\": " << renderer_->renderHeight() << ",\n"
           << "  \"msaaSamples\": " << renderer_->activeMsaaSamples() << ",\n"
           << "  \"renderPath\": "
           << std::quoted(rendererSettings_.renderPath == RenderPath::Deferred ? "deferred" : "forward") << ",\n"
           << "  \"shadingMode\": "
           << std::quoted(rendererSettings_.shadingMode == ShadingMode::Stylized ? "stylized" : "physicallyBased")
           << ",\n"
           << "  \"stylizedPreset\": " << static_cast<int>(rendererSettings_.stylizedPreset) << ",\n"
           << "  \"stylizedDitherEnabled\": " << (rendererSettings_.stylizedDitherEnabled ? "true" : "false")
           << ",\n"
           << "  \"stylizedHeightFogEnabled\": " << (rendererSettings_.stylizedHeightFogEnabled ? "true" : "false")
           << ",\n"
           << "  \"stylizedColorGradingEnabled\": "
           << (rendererSettings_.stylizedColorGradingEnabled ? "true" : "false") << ",\n"
           << "  \"skinningEnabled\": " << (model_ != nullptr && model_->hasSkinning() ? "true" : "false") << ",\n"
           << "  \"animationEnabled\": " << (animationEnabled_ ? "true" : "false") << ",\n"
           << "  \"skinningDebugView\": " << rendererSettings_.skinningDebugView << ",\n"
           << "  \"jointCount\": " << (model_ == nullptr ? 0U : model_->jointCount()) << ",\n"
           << "  \"animationCount\": " << (model_ == nullptr ? 0U : model_->animationCount()) << ",\n"
           << "  \"lightStressScene\": " << (lightStressDemoEnabled_ ? "true" : "false") << ",\n"
           << "  \"instanceStressScene\": " << (instanceStressDemoEnabled_ ? "true" : "false") << ",\n"
           << "  \"instanceOptimizationEnabled\": "
           << (rendererSettings_.instanceOptimizationEnabled ? "true" : "false") << ",\n"
           << "  \"frustumCullingEnabled\": " << (rendererSettings_.frustumCullingEnabled ? "true" : "false")
           << ",\n"
           << "  \"lodSelectionEnabled\": " << (rendererSettings_.lodSelectionEnabled ? "true" : "false") << ",\n"
           << "  \"stressInstanceCount\": "
           << (instanceStressDemoEnabled_ ? 2500 : (lightStressDemoEnabled_ ? 100 : 1)) << ",\n"
           << "  \"submittedInstances\": " << renderer_->submittedInstanceCount() << ",\n"
           << "  \"visibleInstances\": " << renderer_->visibleInstanceCount() << ",\n"
           << "  \"culledInstances\": " << renderer_->culledInstanceCount() << ",\n"
           << "  \"lod0Instances\": " << renderer_->lodInstanceCounts()[0] << ",\n"
           << "  \"lod1Instances\": " << renderer_->lodInstanceCounts()[1] << ",\n"
           << "  \"lod2Instances\": " << renderer_->lodInstanceCounts()[2] << ",\n"
           << "  \"renderedInstanceTriangles\": " << renderer_->renderedInstanceTriangleCount() << ",\n"
           << "  \"instancePreparationMs\": " << renderer_->instancePreparationMilliseconds() << ",\n"
           << "  \"localLightCount\": " << rendererSettings_.localLights.size() << ",\n"
           << "  \"pointLightCount\": " << rendererSettings_.localLights.size() - spotLightCount << ",\n"
           << "  \"spotLightCount\": " << spotLightCount << ",\n"
           << "  \"drawCalls\": " << renderer_->drawCallCount() << ",\n"
           << "  \"rasterVisibility\": " << rasterVisibilityJson(*renderer_) << ",\n"
           << "  \"cpuFrameP50Ms\": " << percentile(benchmarkCpuFrameTimes_, 0.50) << ",\n"
           << "  \"cpuFrameP95Ms\": " << percentile(benchmarkCpuFrameTimes_, 0.95) << ",\n"
           << "  \"gpuFrameP50Ms\": " << gpuFrameP50 << ",\n"
           << "  \"gpuFrameP95Ms\": " << percentile(benchmarkGpuFrameTimes_, 0.95) << ",\n"
           << "  \"gpuBeamP50Ms\": " << percentile(benchmarkBeamGpuTimes_, 0.50) << ",\n"
           << "  \"gpuBeamP95Ms\": " << percentile(benchmarkBeamGpuTimes_, 0.95) << ",\n"
           << "  \"gpuCausticsP50Ms\": " << percentile(benchmarkCausticsGpuTimes_, 0.50) << ",\n"
           << "  \"gpuCausticsP95Ms\": " << percentile(benchmarkCausticsGpuTimes_, 0.95) << ",\n"
           << "  \"cpuFrameMeasurements\": " << benchmarkCpuFrameTimes_.size() << ",\n"
           << "  \"gpuFrameMeasurements\": " << benchmarkGpuFrameTimes_.size() << ",\n"
           << "  \"gpuBeamMeasurements\": " << benchmarkBeamGpuTimes_.size() << ",\n"
           << "  \"gpuCausticsMeasurements\": " << benchmarkCausticsGpuTimes_.size() << ",\n"
           << "  \"gpuPasses\": {\n";
    std::size_t passIndex = 0U;
    for (const auto& [name, samples] : benchmarkPassGpuTimes_) {
        report << "    " << std::quoted(name) << ": {"
               << "\"p50Ms\": " << percentile(samples, 0.50) << ", "
               << "\"p95Ms\": " << percentile(samples, 0.95) << ", "
               << "\"measurements\": " << samples.size() << "}"
               << (++passIndex < benchmarkPassGpuTimes_.size() ? "," : "") << "\n";
    }
    report << "  },\n  \"cpuPasses\": {\n";
    std::size_t cpuPassIndex = 0U;
    for (const auto& [name, samples] : benchmarkPassCpuTimes_) {
        report << "    " << std::quoted(name) << ": {"
               << "\"p50Ms\": " << percentile(samples, 0.50) << ", "
               << "\"p95Ms\": " << percentile(samples, 0.95) << ", "
               << "\"measurements\": " << samples.size() << "}"
               << (++cpuPassIndex < benchmarkPassCpuTimes_.size() ? "," : "") << "\n";
    }
    report << "  },\n  \"firstFrameCpuPasses\": {\n";
    for (std::size_t i = 0; i < benchmarkFirstFrameCpuPasses_.size(); ++i) {
        const auto& [name, milliseconds] = benchmarkFirstFrameCpuPasses_[i];
        report << "    " << std::quoted(name) << ": " << milliseconds
               << (i + 1 < benchmarkFirstFrameCpuPasses_.size() ? "," : "") << "\n";
    }
    report << "  },\n  \"vulkanCounters\": {\n";
    std::size_t counterIndex = 0;
    for (const auto& [name, samples] : benchmarkVulkanCounters_) {
        report << "    " << std::quoted(name) << ": {\"p50\": " << percentile(samples, 0.50)
               << ", \"p95\": " << percentile(samples, 0.95) << ", \"measurements\": " << samples.size() << "}"
               << (++counterIndex < benchmarkVulkanCounters_.size() ? "," : "") << "\n";
    }
    report << "  },\n  \"frameTraceVersion\": 1,\n  \"frameTrace\": [\n";
    for (std::size_t i = 0; i < benchmarkFrameTrace_.size(); ++i)
        report << benchmarkFrameTrace_[i] << (i + 1 < benchmarkFrameTrace_.size() ? "," : "") << "\n";
    report << "  ],\n"
           << "  \"renderMemoryBytes\": " << renderer_->estimatedRenderMemoryBytes() << ",\n"
           << "  \"estimatedOpaqueTrafficBytesPerFrame\": " << opaqueTrafficBytes << ",\n"
           << "  \"estimatedOpaqueTrafficGiBPerSecondAtGpuP50\": " << estimatedOpaqueTrafficGiBPerSecond << ",\n"
           << "  \"textureMemoryBytes\": " << loadedTextureMemoryBytes_ << ",\n"
           << "  \"geometryMemoryBytes\": " << geometryMemoryBytes << ",\n"
           << "  \"totalMeasuredMemoryBytes\": "
           << renderer_->estimatedRenderMemoryBytes() + loadedTextureMemoryBytes_ + geometryMemoryBytes << "\n"
           << "}\n";
    if (const char* destination = std::getenv("IRIS_BENCHMARK_PT_EXPORT")) {
        if (editorSession_.backend() != EditorRenderBackend::GpuPathTraced)
            throw std::runtime_error("PT benchmark export requires GPU PT");
        const auto write = [&](const pathtracer::RenderImage* image, const char* suffix) {
            if (!image) throw std::runtime_error("GPU PT export requires the latest input to be rendered");
            pathtracer::writeRenderOutput(
                *image, pathtracer::RenderOutput::Beauty,
                std::filesystem::u8path(std::string(destination) + suffix),
                {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
        };
        // Explicit diagnostic export happens after measured wall-clock frames.
        write(renderer_->gpuPathTracedImage(), "-raw");
        if (rendererSettings_.gpuTemporalDenoise) write(renderer_->gpuAccumulatedImage(), "-accumulated");
        if (rendererSettings_.gpuSpatialDenoise) write(renderer_->gpuSpatialImage(), "-denoised");
        std::string error;
        if (!renderer_->saveScreenshot(std::filesystem::u8path(std::string(destination) + "-viewport.png"), error))
            throw std::runtime_error(error);
    }
    std::cout << "Saved renderer benchmark: " << benchmarkOutputPath_ << '\n';
}
