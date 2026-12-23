#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "pathtracer/ReferenceComparison.h"
#include "pathtracer/SceneSnapshotCapture.h"
#include <cstring>
#include <fstream>
#include <iomanip>

namespace {
void hashBytes(std::uint64_t& hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t index = 0U; index < size; ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ULL;
    }
}

template <typename T> void hashValue(std::uint64_t& hash, const T& value) {
    hashBytes(hash, &value, sizeof(value));
}

void hashString(std::uint64_t& hash, const std::string& value) {
    hashBytes(hash, value.data(), value.size());
    const unsigned char terminator = 0U;
    hashBytes(hash, &terminator, 1U);
}
} // namespace

EditorCpuPreviewSettingsPayload Application::cpuPreviewSettings() const {
    EditorCpuPreviewSettingsPayload settings;
    settings.scaleMode = cpuPreviewScaleMode_;
    settings.samplesPerPixel = cpuPreviewSamplesPerPixel_;
    settings.maxDepth = cpuPreviewMaxDepth_;
    settings.seed = cpuPreviewSeed_;
    settings.output = cpuPreviewOutput_;
    settings.denoise = cpuPreviewDenoise_;
    settings.atrousIterations = cpuPreviewAtrousIterations_;
    settings.temporalDenoise = cpuPreviewTemporalDenoise_;
    settings.fireflyClamp = cpuPreviewFireflyClamp_;
    settings.powerWeightedLights = cpuPreviewPowerWeightedLights_;
    settings.ggxVndf = cpuPreviewGgxVndf_;
    return settings;
}

std::uint64_t Application::cpuPreviewInputSignature(int width, int height) const {
    std::uint64_t hash = 1469598103934665603ULL;
    hashValue(hash, sceneGeneration_);
    hashValue(hash, width);
    hashValue(hash, height);
    hashValue(hash, cpuPreviewScaleMode_);
    hashValue(hash, cpuPreviewOutput_);
    hashValue(hash, cpuPreviewSamplesPerPixel_);
    hashValue(hash, cpuPreviewMaxDepth_);
    hashValue(hash, cpuPreviewSeed_);
    hashValue(hash, cpuPreviewDenoise_);
    hashValue(hash, cpuPreviewTemporalDenoise_);
    hashValue(hash, cpuPreviewFireflyClamp_);
    hashValue(hash, cpuPreviewAtrousIterations_);
    hashValue(hash, cpuPreviewPowerWeightedLights_);
    hashValue(hash, cpuPreviewGgxVndf_);

    const CameraOrbitState camera = camera_.orbitState();
    hashValue(hash, camera.target.x);
    hashValue(hash, camera.target.y);
    hashValue(hash, camera.target.z);
    hashValue(hash, camera.yawDegrees);
    hashValue(hash, camera.pitchDegrees);
    hashValue(hash, camera.distance);
    hashValue(hash, camera.fieldOfViewDegrees);
    hashValue(hash, camera.farPlane);

    for (const SceneEntity& entity : scene_.entities()) {
        hashValue(hash, entity.id);
        hashValue(hash, entity.parent);
        const std::uintptr_t model = reinterpret_cast<std::uintptr_t>(entity.model.get());
        hashValue(hash, model);
        hashString(hash, entity.modelResource);
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                hashValue(hash, entity.worldTransform[column][row]);
            }
        }
        hashValue(hash, entity.tint.x);
        hashValue(hash, entity.tint.y);
        hashValue(hash, entity.tint.z);
        hashValue(hash, entity.visible);
        hashValue(hash, entity.enabledByPreset);
        hashValue(hash, entity.castsShadow);
        if (entity.light) {
            hashValue(hash, entity.light->type);
            hashValue(hash, entity.light->intensity);
            hashValue(hash, entity.light->range);
            hashValue(hash, entity.light->outerAngleDegrees);
            hashValue(hash, entity.light->color.x);
            hashValue(hash, entity.light->color.y);
            hashValue(hash, entity.light->color.z);
        }
    }

    hashValue(hash, rendererSettings_.lightDirection.x);
    hashValue(hash, rendererSettings_.lightDirection.y);
    hashValue(hash, rendererSettings_.lightDirection.z);
    hashValue(hash, rendererSettings_.diffuseStrength);
    hashValue(hash, rendererSettings_.backgroundColor.x);
    hashValue(hash, rendererSettings_.backgroundColor.y);
    hashValue(hash, rendererSettings_.backgroundColor.z);
    hashValue(hash, rendererSettings_.environmentIntensity);
    hashValue(hash, rendererSettings_.iblEnabled);
    hashValue(hash, rendererSettings_.skyboxEnabled);
    hashValue(hash, rendererSettings_.environmentPreset);
    for (const LocalLight& light : rendererSettings_.localLights) {
        hashValue(hash, light.type);
        hashValue(hash, light.position.x);
        hashValue(hash, light.position.y);
        hashValue(hash, light.position.z);
        hashValue(hash, light.direction.x);
        hashValue(hash, light.direction.y);
        hashValue(hash, light.direction.z);
        hashValue(hash, light.color.x);
        hashValue(hash, light.color.y);
        hashValue(hash, light.color.z);
        hashValue(hash, light.intensity);
        hashValue(hash, light.radius);
        hashValue(hash, light.outerConeCosine);
    }
    return hash;
}

void Application::updateCpuPreview(int width, int height) {
    const auto now = std::chrono::steady_clock::now();
    const std::uint64_t observed = cpuPreviewInputSignature(width, height);
    if (observed != cpuPreviewObservedSignature_) {
        cpuPreviewObservedSignature_ = observed;
        cpuPreviewLastInputChange_ = now;
        cpuPreviewTaskSignature_ = 0U;
        cpuPreviewTaskId_ = 0U;
        cpuPreviewTask_.cancel();
    }

    if (cpuPreviewRestartRequested_) {
        cpuPreviewRestartRequested_ = false;
        cpuPreviewTaskSignature_ = 0U;
        cpuPreviewTaskId_ = 0U;
        cpuPreviewTask_.cancel();
        cpuPreviewLastInputChange_ = now - std::chrono::milliseconds(100);
    }
    if (cpuPreviewSingleFrameRefresh_) {
        const auto publication = cpuPreviewTask_.progressSnapshot();
        if (publication && publication->taskId == cpuPreviewTaskId_ &&
            (publication->status == pathtracer::RenderStatus::Completed ||
             publication->status == pathtracer::RenderStatus::Failed)) {
            cpuPreviewSingleFrameRefresh_ = false;
            cpuPreviewTask_.setPaused(cpuPreviewPaused_);
        }
    }
    if (cpuPreviewPaused_ && !cpuPreviewSingleFrameRefresh_) {
        uploadCpuPreviewTexture();
        return;
    }

    const auto idle = now - cpuPreviewLastInputChange_;
    if (idle < std::chrono::milliseconds(75)) return;

    int divisor = 1;
    if (cpuPreviewScaleMode_ == 0 && !cpuPreviewSingleFrameRefresh_) {
        divisor = idle < std::chrono::milliseconds(450) ? 4 : (idle < std::chrono::milliseconds(1200) ? 2 : 1);
    } else if (cpuPreviewScaleMode_ == 1) {
        divisor = 4;
    } else if (cpuPreviewScaleMode_ == 2) {
        divisor = 2;
    }
    const int previewWidth = std::max(width / divisor, 1);
    const int previewHeight = std::max(height / divisor, 1);
    std::uint64_t taskSignature = observed;
    hashValue(taskSignature, previewWidth);
    hashValue(taskSignature, previewHeight);
    if (taskSignature == cpuPreviewTaskSignature_ && cpuPreviewTaskId_ != 0U) {
        uploadCpuPreviewTexture();
        return;
    }

    pathtracer::RenderSettings settings;
    settings.width = static_cast<std::uint32_t>(previewWidth);
    settings.height = static_cast<std::uint32_t>(previewHeight);
    settings.samplesPerPixel = static_cast<std::uint32_t>(cpuPreviewSamplesPerPixel_);
    settings.maxDepth = static_cast<std::uint32_t>(cpuPreviewMaxDepth_);
    settings.seed = static_cast<std::uint32_t>(cpuPreviewSeed_);
    settings.progressPublishMilliseconds = 100U;
    settings.lightSelectionStrategy = cpuPreviewPowerWeightedLights_
                                          ? pathtracer::LightSelectionStrategy::PowerWeighted
                                          : pathtracer::LightSelectionStrategy::Uniform;
    settings.ggxSamplingStrategy = cpuPreviewGgxVndf_ ? pathtracer::GgxSamplingStrategy::VisibleNormals
                                                      : pathtracer::GgxSamplingStrategy::Distribution;
    pathtracer::DenoiseSettings denoise;
    denoise.enabled = cpuPreviewDenoise_;
    denoise.temporalEnabled = cpuPreviewDenoise_ && cpuPreviewTemporalDenoise_;
    denoise.atrousIterations = static_cast<std::uint32_t>(cpuPreviewAtrousIterations_);
    denoise.fireflyClampEnabled = cpuPreviewFireflyClamp_;
    try {
        pathtracer::SceneSnapshot snapshot = pathtracer::captureSceneSnapshot(
            scene_, camera_, static_cast<float>(width) / static_cast<float>(height), rendererSettings_);
        cpuPreviewTaskId_ = cpuPreviewTask_.start(
            std::move(snapshot), settings, static_cast<pathtracer::RenderOutput>(cpuPreviewOutput_), denoise);
        cpuPreviewTaskSignature_ = taskSignature;
        cpuPreviewUploadedTaskId_ = 0U;
        cpuPreviewUploadedSamples_ = 0U;
        cpuPreviewProgress_ = cpuPreviewTask_.progressSnapshot();
    } catch (const std::exception& error) {
        cpuPreviewSingleFrameRefresh_ = false;
        cpuPreviewTaskId_ = 0U;
        cpuPreviewTaskSignature_ = 0U;
        statusMessage_ = std::string("CPU preview failed: ") + error.what();
    }
    uploadCpuPreviewTexture();
}

void Application::uploadCpuPreviewTexture() {
    const auto publication = cpuPreviewTask_.progressSnapshot();
    if (!publication || publication->taskId != cpuPreviewTaskId_) return;
    cpuPreviewProgress_ = publication;
    const pathtracer::StagingImage& staging = publication->staging;
    if (staging.rgba.empty() || (cpuPreviewUploadedTaskId_ == publication->taskId &&
                                 cpuPreviewUploadedSamples_ == staging.completedSamples)) {
        return;
    }

    GLint activeTexture = 0;
    GLint previousBinding = 0;
    GLint unpackAlignment = 0;
    GLint unpackBuffer = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousBinding);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpackAlignment);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuffer);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0U);
    if (cpuPreviewTexture_ == 0U) {
        glGenTextures(1, &cpuPreviewTexture_);
        glBindTexture(GL_TEXTURE_2D, cpuPreviewTexture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, cpuPreviewTexture_);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (cpuPreviewTextureWidth_ != static_cast<int>(staging.width) ||
        cpuPreviewTextureHeight_ != static_cast<int>(staging.height)) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(staging.width),
                     static_cast<GLsizei>(staging.height), 0, GL_RGBA, GL_UNSIGNED_BYTE, staging.rgba.data());
        cpuPreviewTextureWidth_ = static_cast<int>(staging.width);
        cpuPreviewTextureHeight_ = static_cast<int>(staging.height);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(staging.width),
                        static_cast<GLsizei>(staging.height), GL_RGBA, GL_UNSIGNED_BYTE, staging.rgba.data());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, unpackAlignment);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(unpackBuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousBinding));
    glActiveTexture(static_cast<GLenum>(activeTexture));
    cpuPreviewUploadedTaskId_ = publication->taskId;
    cpuPreviewUploadedSamples_ = staging.completedSamples;
}

void Application::exportCpuPreview() {
    const auto publication = cpuPreviewTask_.progressSnapshot();
    if (!publication || publication->taskId != cpuPreviewTaskId_ || publication->image.completedSamples == 0U) {
        statusMessage_ = "CPU preview has no published samples to export.";
        return;
    }
    std::filesystem::path stem = nextScreenshotPath();
    stem.replace_extension();
    try {
        pathtracer::writeReferenceImage(publication->image, stem);
        pathtracer::writeReferenceAovs(publication->image, stem);
        if (!publication->denoised.empty()) {
            pathtracer::writeDenoisedImage(publication->denoised, stem.string() + "-denoised");
        }
        statusMessage_ = "Exported CPU raw/denoised Beauty, HDR, and AOVs: " + stem.string();
    } catch (const std::exception& error) {
        statusMessage_ = std::string("CPU preview export failed: ") + error.what();
    }
}

void Application::captureReferenceComparison(int width, int height) {
    referenceComparisonComplete_ = true;
    try {
        std::filesystem::create_directories(referenceComparisonDirectory_);
        const std::filesystem::path rasterPath = referenceComparisonDirectory_ / "raster.png";
        std::string screenshotError;
        if (!renderer_->saveScreenshot(rasterPath, screenshotError)) {
            throw std::runtime_error("Raster capture failed: " + screenshotError);
        }

        pathtracer::RenderSettings settings;
        settings.width = static_cast<std::uint32_t>(width);
        settings.height = static_cast<std::uint32_t>(height);
        settings.samplesPerPixel = referenceComparisonSamples_;
        settings.maxDepth = referenceComparisonMaxDepth_;
        settings.seed = referenceComparisonSeed_;
        const float aspectRatio = static_cast<float>(width) / static_cast<float>(height);
        pathtracer::ProgressiveRenderer progressive(
            pathtracer::captureSceneSnapshot(scene_, camera_, aspectRatio, rendererSettings_), settings);
        std::cout << "Reference comparison: tracing " << width << 'x' << height << " at "
                  << referenceComparisonSamples_ << " SPP...\n";
        while (progressive.renderPass()) {
        }
        if (!progressive.complete()) {
            throw std::runtime_error("Path-traced comparison did not complete");
        }

        const pathtracer::RenderImage& image = progressive.image();
        const std::filesystem::path aovStem = referenceComparisonDirectory_ / "aov" / "path-traced";
        pathtracer::writeReferenceImage(image, aovStem);
        pathtracer::writeReferenceAovs(image, aovStem);
        pathtracer::ReferenceComparisonOptions options;
        options.exposure = rendererSettings_.exposure;
        options.toneMapping = rendererSettings_.toneMapping;
        options.targetSamplesPerPixel = settings.samplesPerPixel;
        options.maxDepth = settings.maxDepth;
        options.seed = settings.seed;
        options.sceneName = currentScenePath_.empty() ? currentModelPath_.filename().u8string()
                                                      : currentScenePath_.filename().u8string();
        const pathtracer::ReferenceComparisonMetrics metrics =
            pathtracer::writeReferenceComparison(image, rasterPath, referenceComparisonDirectory_, options);
        std::cout << std::fixed << std::setprecision(6)
                  << "Reference comparison complete: MAE=" << metrics.meanAbsoluteError
                  << ", RMSE=" << metrics.rootMeanSquaredError << ", changed=" << metrics.changedFraction * 100.0
                  << "%\n"
                  << "Artifacts: " << referenceComparisonDirectory_.string() << '\n';
        statusMessage_ = "Raster/path-traced comparison saved: " + referenceComparisonDirectory_.string();
    } catch (const std::exception& error) {
        referenceComparisonFailed_ = true;
        statusMessage_ = "Reference comparison failed: " + std::string(error.what());
        std::cerr << statusMessage_ << '\n';
    }
    glfwSetWindowShouldClose(window_, GLFW_TRUE);
}
