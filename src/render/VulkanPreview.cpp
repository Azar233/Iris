#include "render/Renderer.h"
#include "render/Camera.h"
#include "render/RenderTarget.h"
#include "pathtracer/SceneSnapshotCapture.h"
#include "asset/InputManifest.h"
#include <glad/gl.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <glm/trigonometric.hpp>
void Renderer::renderVulkan(const std::vector<RenderItem>& items, const Camera& camera,
                            const RendererSettings& settings, int width, int height) {
#ifdef IRIS_HAS_VULKAN
    cpuPassTimings_.clear();
    gpuPassTimings_.clear();
    auto intervalStart = std::chrono::steady_clock::now();
    const auto recordCpu = [&](const char* name) {
        const auto now = std::chrono::steady_clock::now();
        cpuPassTimings_.emplace_back(name, std::chrono::duration<double, std::milli>(now - intervalStart).count());
        intervalStart = now;
    };
    if (settings.water.enabled || settings.atmosphere.enabled)
        throw std::runtime_error(
            "Vulkan baseline requires a mesh scene without ShaderScene, Enscape, water or atmosphere");
    if (settings.vulkanPathTraced) {
        const float scale =
            std::min(1.0f, static_cast<float>(pathtracer::gpuMaximumDimension) / std::max(width, height));
        width = std::max(1, static_cast<int>(width * scale));
        height = std::max(1, static_cast<int>(height * scale));
    }
    pathtracer::SnapshotCamera snapshotCamera;
    snapshotCamera.verticalFieldOfViewRadians = glm::radians(camera.fieldOfView());
    snapshotCamera.position = camera.position();
    snapshotCamera.view = camera.viewMatrix();
    snapshotCamera.aspectRatio = static_cast<float>(width) / height;
    snapshotCamera.projection = camera.projectionMatrix(snapshotCamera.aspectRatio);
    pathtracer::SceneSnapshotBuilder builder(snapshotCamera,
                                             pathtracer::captureSceneLighting(settings, camera.position().y));
    for (const auto& item : items) {
        if (item.asset && item.visible)
            builder.addModel(item.asset, item.entityId, "", item.modelMatrix, item.tint, item.castsShadow);
    }
    auto snapshot = builder.finish();
    std::vector<std::uint8_t> rgba;
    bool measured = true, initialized = false, displayUpdated = true, historyRestarted = false;
    recordCpu("Vulkan.Snapshot");
    if (settings.vulkanPathTraced) {
        vulkanRaster_.reset();
        // Hash only consumed immutable scene inputs, with explicit fields to avoid padding.
        std::string bytes;
        const auto append = [&](const auto& value) {
            bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
        };
        append(width);
        append(height);
        append(settings.gpuPathTracingSpp);
        append(settings.gpuPathTracingDepth);
        append(settings.gpuPathTracingSeed);
        append(snapshotCamera.view);
        append(snapshotCamera.verticalFieldOfViewRadians);
        const auto& light = snapshot.lighting();
        append(light.environment.backgroundColor);
        append(light.environment.intensity);
        append(light.environment.visibleToCamera);
        bytes += light.environment.sourcePath.generic_u8string();
        for (const auto& l : light.localLights) {
            append(l.type);
            append(l.position);
            append(l.direction);
            append(l.radiance);
            append(l.radius);
            append(l.outerConeCosine);
        }
        for (const auto& asset : snapshot.assets()) {
            const auto pointer = reinterpret_cast<std::uintptr_t>(asset.model.get());
            append(pointer);
        }
        for (const auto& instance : snapshot.instances()) {
            append(instance.entityId);
            append(instance.assetIndex);
            append(instance.meshIndex);
            append(instance.objectToWorld);
            append(instance.tint);
            append(instance.castsShadow);
        }
        const auto nonDirectionalKey = capture::fingerprintBytes(bytes);
        append(light.directional.direction);
        append(light.directional.radiance);
        const auto key = capture::fingerprintBytes(bytes);
        const bool wait =
            std::getenv("MYRENDERER_BENCHMARK_OUTPUT") != nullptr && !std::getenv("IRIS_GPU_PT_ASYNC_TEST");
        vulkanPathTracingInputPending_ = false;
        const auto oldCompletion =
            vulkanPathTracer_ ? vulkanPathTracer_->statistics().completedSampleDispatches : 0;
        if (!vulkanPathTracer_ || key != vulkanPathTracingKey_) {
            // The caller supplies the latest snapshot every UI frame; leaving
            // the key unchanged coalesces edits without queuing old snapshots.
            if (vulkanPathTracer_ && !wait && nonDirectionalKey == vulkanPathTracingNonDirectionalKey_ &&
                vulkanPathTracer_->shouldDeferRestart() && !vulkanPathTracer_->pollForRestart()) {
                vulkanPathTracingInputPending_ = true;
            } else {
                pathtracer::RenderSettings sampling;
                sampling.width = width;
                sampling.height = height;
                sampling.samplesPerPixel = settings.gpuPathTracingSpp;
                sampling.maxDepth = settings.gpuPathTracingDepth;
                sampling.seed = settings.gpuPathTracingSeed;
                if (!vulkanPathTracer_ || !vulkanPathTracer_->restart(snapshot, sampling)) {
                    auto candidate = std::make_unique<iris::vulkan::VulkanPathTracer>(
                        shaderDirectory_ / "vulkan", snapshot, sampling,
                        std::getenv("IRIS_VULKAN_REQUIRE_VALIDATION") != nullptr);
                    vulkanPathTracer_ = std::move(candidate);
                    initialized = true;
                }
                vulkanPathTracingKey_ = key;
                historyRestarted = true;
                vulkanPathTracingNonDirectionalKey_ = nonDirectionalKey;
                ++vulkanBackendGeneration_;
            }
        }
        recordCpu("Vulkan.PrepareBackend");
        vulkanPathTracer_->setTemporalFrame(gpuTemporalFrame_, gpuTemporalFps_);
        vulkanPathTracer_->setTemporalDenoise(settings.gpuTemporalDenoise);
        vulkanPathTracer_->setSpatialDenoise(settings.gpuSpatialDenoise);
        const auto previousSamples = vulkanPathTracer_->completedSamples();
        // Frozen benchmarks deliberately step one complete SPP per measured frame.
        // Interactive frames only poll the fence and keep the latest completed image.
        displayUpdated = vulkanPathTracer_->renderPreview(settings.exposure, settings.toneMapping, wait);
        measured = vulkanPathTracer_->completedSamples() > previousSamples ||
                   vulkanPathTracer_->statistics().completedSampleDispatches > (initialized ? 0 : oldCompletion);
        vulkanStatistics_ = vulkanPathTracer_->statistics();
        // Only consume guides after renderPreview publishes a completed preview.
        // Draining its in-flight sample here would bypass displayUpdated and leave
        // the viewport showing an older SPP even after accumulation finishes.
        if (std::getenv("IRIS_GPU_PT_GUIDES") && displayUpdated && vulkanPathTracer_->completedSamples())
            vulkanPathTracer_->temporalGuides();
        recordCpu(measured ? "Vulkan.ActivePass" : "Vulkan.CompletedPass");
        if (displayUpdated)
            rgba = vulkanPathTracer_->previewRgba();
        else if (historyRestarted) {
            rgba = vulkanPathTracer_->previewRgba();
            displayUpdated = true;
        }
        // Display conversion is part of the GPU ray-generation/resolve dispatch.
    } else {
        vulkanPathTracingInputPending_ = false;
        vulkanPathTracer_.reset();
        if (!vulkanRaster_) {
            vulkanRaster_ = std::make_unique<iris::vulkan::VulkanRaster>(
                shaderDirectory_ / "vulkan", std::getenv("IRIS_VULKAN_REQUIRE_VALIDATION") != nullptr);
            initialized = true;
            ++vulkanBackendGeneration_;
        }
        recordCpu("Vulkan.PrepareBackend");
        rgba = vulkanRaster_->render(snapshot, width, height, settings.exposure, settings.toneMapping,
                                     settings.cullBackFaces, settings.vulkanRayQueryShadows,
                                     settings.vulkanShadowDebug, settings.frustumCullingEnabled);
        vulkanStatistics_ = vulkanRaster_->statistics();
        rasterVisibility_ = vulkanStatistics_.visibility;
        recordCpu("Vulkan.ActivePass");
    }
    vulkanStatistics_.backendGeneration = vulkanBackendGeneration_;
    vulkanStatistics_.backendInitializedThisFrame = initialized;
    if (measured) {
        hasGpuFrameTime_ = true;
        gpuFrameTimeMilliseconds_ = latestGpuFrameMeasurementMilliseconds_ = vulkanStatistics_.gpuMilliseconds;
        ++gpuFrameMeasurementSerial_;
        const auto gpuPass = [&](const char* name, double value) {
            gpuPassTimings_.push_back({name, value, value, gpuFrameMeasurementSerial_});
        };
        if (settings.vulkanPathTraced)
            gpuPass("Vulkan.TraceRaysAndBarrier", vulkanStatistics_.gpuMilliseconds);
        else {
            gpuPass("Vulkan.Upload", vulkanStatistics_.uploadGpuMilliseconds);
            gpuPass("Vulkan.Draw", vulkanStatistics_.drawGpuMilliseconds);
            gpuPass("Vulkan.ReadbackCopy", vulkanStatistics_.readbackGpuMilliseconds);
            if (settings.vulkanRayQueryShadows)
                gpuPass("Vulkan.Acceleration", vulkanStatistics_.accelerationGpuMilliseconds);
        }
    }
    // Vulkan's upper-left readback becomes the existing OpenGL presentation
    // texture's lower-left storage. The host only displays the Vulkan result.
    const auto stride = static_cast<std::size_t>(width) * 4;
    if (!settings.vulkanPathTraced)
        for (int y = 0; y < height / 2; ++y)
            for (std::size_t x = 0; x < stride; ++x)
                std::swap(rgba[static_cast<std::size_t>(y) * stride + x],
                          rgba[static_cast<std::size_t>(height - 1 - y) * stride + x]);
    vulkanStatistics_.displayUploads = displayUpdated ? 1U : 0U;
    if (displayUpdated) {
        renderTarget_->resize(width, height, 1);
        GLint previousTexture = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->colorTexture());
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
        recordCpu("Vulkan.DisplayUpload");
    }
    drawCallCount_ = vulkanStatistics_.draws;
    if (measured) {
        const auto& s = vulkanStatistics_;
        // Nested intervals of ActivePass, not additional independent frame costs.
        cpuPassTimings_.emplace_back("Vulkan.Pass.Geometry", s.geometryPreparationMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Pass.Resources", s.resourcePreparationMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.AssetFingerprint", s.assetFingerprintMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.MeshFingerprint", s.meshFingerprintMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.TextureFingerprint", s.textureFingerprintMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.TextureInput", s.textureInputMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.Environment", s.environmentPreparationMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Detail.ShaderInput", s.shaderInputMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Pass.PipelineSubset", s.pipelineCreationMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Pass.SubmitWait", s.submitWaitMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Pass.Readback", s.readbackMilliseconds);
        cpuPassTimings_.emplace_back("Vulkan.Pass.Release", s.resourceReleaseMilliseconds);
    }
#else
    (void)items;
    (void)camera;
    (void)settings;
    (void)width;
    (void)height;
    throw std::runtime_error("Vulkan backend unavailable; configure IRIS_ENABLE_VULKAN=ON");
#endif
}
const pathtracer::RenderImage* Renderer::gpuPathTracedImage() const {
#ifdef IRIS_HAS_VULKAN
    return vulkanPathTracer_ && !vulkanPathTracingInputPending_ ? &vulkanPathTracer_->image() : nullptr;
#else
    return nullptr;
#endif
}
const pathtracer::RenderImage* Renderer::gpuAccumulatedImage() const {
#ifdef IRIS_HAS_VULKAN
    return vulkanPathTracer_ && !vulkanPathTracingInputPending_ ? &vulkanPathTracer_->accumulatedImage() : nullptr;
#else
    return nullptr;
#endif
}
const pathtracer::RenderImage* Renderer::gpuSpatialImage() const {
#ifdef IRIS_HAS_VULKAN
    return vulkanPathTracer_ && !vulkanPathTracingInputPending_ ? &vulkanPathTracer_->spatialImage() : nullptr;
#else
    return nullptr;
#endif
}
std::optional<unsigned> Renderer::gpuPathTracedSamples() const {
#ifdef IRIS_HAS_VULKAN
    if (vulkanPathTracer_) return vulkanPathTracingInputPending_ ? 0U : vulkanPathTracer_->completedSamples();
#endif
    return {};
}
void Renderer::setTemporalFrame(int frame, int fps) {
    if (fps <= 0) throw std::runtime_error("Temporal FPS must be positive");
    gpuTemporalFrame_ = frame;
    gpuTemporalFps_ = fps;
}
const iris::vulkan::TemporalGuideFrame* Renderer::gpuTemporalGuides() const {
#ifdef IRIS_HAS_VULKAN
    return vulkanPathTracer_ && !vulkanPathTracingInputPending_ ? &vulkanPathTracer_->temporalGuides() : nullptr;
#else
    return nullptr;
#endif
}
