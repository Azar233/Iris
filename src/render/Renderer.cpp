#include "render/Renderer.h"
#include "scene/SceneCapabilities.h"

#include <iostream>

#include <algorithm>
#include <chrono>
#include <iterator>

#include <glad/gl.h>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec4.hpp>
#include <glm/vector_relational.hpp>

#include "render/Camera.h"
#include "render/SelectionOutline.h"
#include "render/EnvironmentMap.h"
#include "asset/InputManifest.h"
#include "render/GBuffer.h"
#include "render/GpuModel.h"
#include "render/PostProcessor.h"
#include "render/RenderPassSequence.h"
#include "render/RenderTarget.h"
#include "render/SceneDrawList.h"
#include "render/Shader.h"
#include "render/ShadowMap.h"
#include "render/ShadowCascade.h"
#include "render/SsaoRenderer.h"
#include "render/Texture2D.h"
#include "render/OpenGlFrame.h"

namespace {

float halton(std::size_t index, unsigned int base) {
    float result = 0.0f;
    float fraction = 1.0f;
    while (index > 0U) {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

} // namespace

Renderer::Renderer(const std::filesystem::path& vertexShaderPath, const std::filesystem::path& fragmentShaderPath)
    : shader_(std::make_unique<Shader>(vertexShaderPath, fragmentShaderPath)),
      gridShader_(std::make_unique<Shader>(vertexShaderPath.parent_path() / "fullscreen.vert",
                                           vertexShaderPath.parent_path() / "infinite_grid.frag")),
      selectionOutline_(std::make_unique<SelectionOutline>(vertexShaderPath.parent_path())),
      environmentMap_(std::make_unique<EnvironmentMap>(vertexShaderPath.parent_path() / "fullscreen.vert",
                                                       vertexShaderPath.parent_path() / "skybox.frag")),
      gBuffer_(std::make_unique<GBuffer>()), shadowMap_(std::make_unique<ShadowMap>()),
      ssaoRenderer_(std::make_unique<SsaoRenderer>(vertexShaderPath.parent_path())),
      shadowShader_(std::make_unique<Shader>(vertexShaderPath.parent_path() / "shadow_depth.vert",
                                             vertexShaderPath.parent_path() / "shadow_depth.frag")),
      transmissionShadowShader_(
          std::make_unique<Shader>(vertexShaderPath.parent_path() / "transmission_shadow.vert",
                                   vertexShaderPath.parent_path() / "transmission_shadow.frag")),
      glassThicknessShader_(std::make_unique<Shader>(vertexShaderPath.parent_path() / "glass_thickness.vert",
                                                     vertexShaderPath.parent_path() / "glass_thickness.frag")),
      gBufferShader_(std::make_unique<Shader>(vertexShaderPath.parent_path() / "gbuffer.vert",
                                              vertexShaderPath.parent_path() / "gbuffer.frag")),
      deferredLightingShader_(std::make_unique<Shader>(vertexShaderPath.parent_path() / "fullscreen.vert",
                                                       vertexShaderPath.parent_path() / "deferred_lighting.frag")),
      renderTarget_(std::make_unique<RenderTarget>()), textureCache_(std::make_unique<TextureCache>()) {
    shaderDirectory_ = vertexShaderPath.parent_path();
    glGenQueries(static_cast<GLsizei>(timingQueries_.size()), timingQueries_.data());
    glGenQueries(static_cast<GLsizei>(passStartQueries_.size()), passStartQueries_.data());
    glGenQueries(static_cast<GLsizei>(passEndQueries_.size()), passEndQueries_.data());
    glGenVertexArrays(1, &fullscreenVertexArray_);
}

Renderer::~Renderer() {
    if (fullscreenVertexArray_ != 0U) glDeleteVertexArrays(1, &fullscreenVertexArray_);
    glDeleteQueries(static_cast<GLsizei>(timingQueries_.size()), timingQueries_.data());
    glDeleteQueries(static_cast<GLsizei>(passStartQueries_.size()), passStartQueries_.data());
    glDeleteQueries(static_cast<GLsizei>(passEndQueries_.size()), passEndQueries_.data());
}
void Renderer::prepareCamera(OpenGlFrame& frame) {
    frame.view = frame.camera.viewMatrix();
    frame.projection =
        frame.camera.projectionMatrix(static_cast<float>(frame.width) / static_cast<float>(frame.height));
    frame.temporalAaActive = frame.settings.temporalAaEnabled && !frame.gBufferDebugActive;
    if (frame.temporalAaActive) {
        const std::size_t sample = temporalFrameIndex_ % 8U + 1U;
        const float jitterX = halton(sample, 2U) - 0.5f;
        const float jitterY = halton(sample, 3U) - 0.5f;
        frame.projection[2][0] += 2.0f * jitterX / static_cast<float>(frame.width);
        frame.projection[2][1] += 2.0f * jitterY / static_cast<float>(frame.height);
    }
    frame.currentViewProjection = frame.projection * frame.view;
    frame.resetTemporalHistory =
        !previousViewProjectionValid_ || !lastTemporalAaEnabled_ || frame.width != lastTemporalWidth_ ||
        frame.height != lastTemporalHeight_ ||
        (previousViewProjectionValid_ &&
         maximumMatrixDifference(frame.currentViewProjection, previousViewProjection_) > 0.35f);
    frame.lightDirection = frame.settings.lightDirection;
    if (glm::dot(frame.lightDirection, frame.lightDirection) < 1e-8f) {
        frame.lightDirection = glm::vec3(-0.45f, -0.8f, -0.35f);
    }
    frame.lightDirection = glm::normalize(frame.lightDirection);
}

void Renderer::drawPostProcessing(const OpenGlFrame& frame) {
    PostProcessSettings postSettings;
    postSettings.toneMapping = frame.gBufferDebugActive ? false : frame.settings.toneMapping;
    postSettings.bloom = frame.gBufferDebugActive ? false : frame.settings.bloom;
    postSettings.encodeSrgb = !frame.gBufferDebugActive;
    postSettings.exposure = frame.gBufferDebugActive ? 1.0f : frame.settings.exposure;
    postSettings.bloomThreshold = frame.settings.bloomThreshold;
    postSettings.bloomIntensity = frame.settings.bloomIntensity;
    postSettings.temporalAa = frame.temporalAaActive;
    postSettings.temporalDebugView = frame.temporalAaActive ? frame.settings.temporalDebugView : 0;
    postSettings.resetTemporalHistory = frame.resetTemporalHistory;
    postSettings.temporalHistoryWeight = frame.settings.temporalHistoryWeight;
    postSettings.depthTexture = renderTarget_->refractiveDepthTexture();
    postSettings.objectMotionTexture = frame.deferredActive ? gBuffer_->motionTexture() : 0U;
    postSettings.inverseCurrentViewProjection = glm::inverse(frame.currentViewProjection);
    postSettings.previousViewProjection =
        previousViewProjectionValid_ ? previousViewProjection_ : frame.currentViewProjection;
    if (!postProcessor_) postProcessor_ = std::make_unique<PostProcessor>(shaderDirectory_);
    postProcessor_->process(*renderTarget_, postSettings);
    drawCallCount_ += postProcessor_->drawCallCount();
}

void Renderer::commitFrameHistory(OpenGlFrame& frame) {
    previousViewProjectionValid_ = frame.temporalAaActive;
    lastTemporalAaEnabled_ = frame.temporalAaActive;
    lastTemporalWidth_ = frame.width;
    lastTemporalHeight_ = frame.height;
    if (frame.temporalAaActive) {
        previousViewProjection_ = frame.currentViewProjection;
        ++temporalFrameIndex_;
    } else {
        temporalFrameIndex_ = 0U;
    }
    if (frame.objectShadowsActive && frame.staticShadowCasters) {
        shadowCacheCasters_ = std::move(frame.shadowCasters);
        shadowCacheCamera_ = frame.currentViewProjection;
        shadowCacheLight_ = frame.lightDirection;
        shadowCacheMatrices_ = frame.cascadeMatrices;
        shadowCacheCascadeCount_ = frame.cascadeCount;
        shadowCacheShaderRevision_ = shadowShader_->revision();
        shadowCacheCulling_ = frame.settings.frustumCullingEnabled;
        shadowDepthCacheValid_ = true;
    } else {
        shadowDepthCacheValid_ = false;
        shadowCacheCasters_.clear();
    }
}

void Renderer::render(const std::vector<RenderItem>& renderItems, const Camera& camera,
                      const RendererSettings& requestedSettings, int width, int height) {
    drawCallCount_ = 0;
    rasterVisibility_ = {};
    shadowVisibility_ = {};
    shadowDepthReused_ = false;
    RendererSettings settings = requestedSettings;
    std::string capabilityError;
    if (!validateCoreRendererSettings(settings, capabilityError)) throw std::runtime_error(capabilityError);
    if (settings.vulkanRaster || settings.vulkanPathTraced) {
        shadowDepthCacheValid_ = false;
        shadowCacheCasters_.clear();
        renderVulkan(renderItems, camera, settings, std::max(width, 1), std::max(height, 1));
        return;
    }
#ifdef IRIS_HAS_VULKAN
    vulkanRaster_.reset();
    vulkanPathTracer_.reset();
#endif
    bufferPreviewNearPlane_ = camera.nearPlane();
    cpuPassTimings_.clear();
    renderedWaterSettings_ = settings.water;
    if (settings.atmosphere.cloudDeterministic) {
        settings.atmosphere.cloudTemporalEnabled = false;
        settings.temporalAaEnabled = false;
        settings.shaderHotReloadEnabled = false;
    }
    width = std::max(width, 1);
    height = std::max(height, 1);
    if (settings.shaderHotReloadEnabled && shaderReloadPollFrame_++ % 15U == 0U) {
        reloadShaderResources(false, &settings);
    }
    renderTarget_->resize(width, height, settings.msaaSamples);
    OpenGlFrame frame{renderItems, camera, settings, width, height};
    frame.deferredActive = settings.renderPath == RenderPath::Deferred;
    frame.gBufferDebugActive = frame.deferredActive && settings.gBufferDebugView != GBufferDebugView::Final;
    frame.ssaoActive = settings.ssaoEnabled || settings.gBufferDebugView == GBufferDebugView::Ssao;
    activeRenderPath_ = settings.renderPath;
    if (frame.deferredActive) {
        gBuffer_->resize(width, height, settings.msaaSamples);
    } else if (gBuffer_->framebuffer() != 0U) {
        // Keep GUI/benchmark memory comparisons honest after switching back
        // from Deferred instead of retaining inactive MRT allocations.
        gBuffer_->destroy();
    }

    const auto timingQuery = beginGpuTiming();
    prepareCamera(frame);
    prepareInstances(frame);
    const int environmentPreset = std::clamp(settings.environmentPreset, 0, 2);
    if (builtEnvironmentPreset_ != environmentPreset) {
        environmentMap_->useHdrSource(environmentPreset);
        builtEnvironmentPreset_ = environmentPreset;
    }

    prepareShadows(frame);
    sortTransparentDraws(frame);
    frame.prepareLocalLights();

    RenderPassSequence sequence(width, height);
    if (frame.objectShadowsActive && !shadowDepthReused_)
        sequence.add("Shadow maps", [&] { drawShadowMaps(frame); });
    if (frame.coloredTransmissionActive)
        sequence.add("Colored transmission shadow", [&] { drawTransmissionShadow(frame); });

    if (frame.deferredActive) {
        sequence.add("G-buffer geometry", [&] { drawGBuffer(frame); });
        if (frame.ssaoActive) sequence.add("SSAO", [&] { drawSsao(frame); });
        sequence.add("Deferred lighting", [&] { drawDeferredLighting(frame); });
    } else {
        sequence.add("Forward opaque HDR scene", [&] { drawForwardOpaque(frame); });
    }
    sequence.add("Forward transparent / refractive scene", [&] { drawTransparency(frame); });
    sequence.add(frame.gBufferDebugActive
                     ? "G-buffer debug output"
                     : (frame.temporalAaActive
                            ? (frame.settings.bloom ? "TAA + bloom + tone map" : "TAA + tone map")
                            : (frame.settings.bloom ? "Bloom + tone map" : "Tone map")),
                 [&] { drawPostProcessing(frame); });
    executePasses(sequence, timingQuery);
    commitFrameHistory(frame);
}
unsigned int Renderer::colorTexture() const {
    return renderTarget_->colorTexture();
}

void Renderer::invalidateTemporalHistory() {
#ifdef IRIS_HAS_VULKAN
    vulkanPathTracingKey_.clear();
    if (vulkanPathTracer_) vulkanPathTracer_->invalidateTemporalHistory();
#endif
    ++historyInvalidationRevision_;
    if (postProcessor_) postProcessor_->invalidateHistory();
    previousViewProjectionValid_ = false;
    temporalFrameIndex_ = 0U;
}

bool Renderer::reloadShaderResources(bool retryPending, const RendererSettings* /*settings*/) {
    const auto report = Shader::reloadChangedShaders(retryPending);
    if (report.failed) {
        shaderReloadFailed_ = true;
        shaderReloadStatus_ = report.message;
        shaderReloadDiagnostics_ = report.diagnostics;
        return false;
    }
    if (report.reloaded) {
        stateCache_.invalidate();
        invalidateTemporalHistory();
        shaderReloadFailed_ = false;
        shaderReloadDiagnostics_.clear();
        shaderReloadStatus_ = "Committed " + std::to_string(report.reloaded) + " shader program(s)";
    } else if (shaderReloadFailed_ && report.pending == 0) {
        shaderReloadFailed_ = false;
        shaderReloadDiagnostics_.clear();
        shaderReloadStatus_ = "Pending Shader reload canceled; prior programs retained";
    }
    return true;
}

TextureCache& Renderer::textureCache() {
    return *textureCache_;
}

bool Renderer::saveScreenshot(const std::filesystem::path& path, std::string& error) const {
    return renderTarget_->savePng(path, error);
}

bool Renderer::saveEditorScreenshot(const std::filesystem::path& path, int width, int height,
                                    std::string& error) const {
    return RenderTarget::saveDefaultFramebufferPng(path, width, height, error);
}

int Renderer::activeMsaaSamples() const {
    return renderTarget_->samples();
}

int Renderer::shadowResolution() const {
    return shadowMap_->resolution();
}

int Renderer::renderWidth() const {
    return renderTarget_->width();
}

int Renderer::renderHeight() const {
    return renderTarget_->height();
}

std::size_t Renderer::estimatedRenderMemoryBytes() const {
    std::size_t previewBytes = 0;
    for (const auto& target : bufferPreviewTargets_)
        if (target) previewBytes += target->estimatedBytes();
    return previewBytes + renderTarget_->estimatedBytes() + gBuffer_->estimatedBytes() +
           (postProcessor_ ? postProcessor_->estimatedBytes() : 0U) + selectionOutline_->estimatedBytes() +
           environmentMap_->estimatedBytes() + shadowMap_->estimatedBytes() + ssaoRenderer_->estimatedBytes();
}

double Renderer::environmentBuildMilliseconds() const {
    return environmentMap_ != nullptr ? environmentMap_->lastBuildMilliseconds() : 0.0;
}

std::size_t Renderer::estimatedOpaqueTrafficBytesPerFrame() const {
    const std::size_t pixels = static_cast<std::size_t>(std::max(renderTarget_->width(), 0)) *
                               static_cast<std::size_t>(std::max(renderTarget_->height(), 0));
    const std::size_t samples = static_cast<std::size_t>(std::max(renderTarget_->samples(), 1));
    if (activeRenderPath_ == RenderPath::Forward) {
        constexpr std::size_t hdrColorAndDepthBytes = 8U + 4U;
        std::size_t traffic = pixels * hdrColorAndDepthBytes * samples;
        if (samples > 1U) {
            traffic += pixels * hdrColorAndDepthBytes * (samples + 1U);
        }
        return traffic;
    }

    constexpr std::size_t gBufferBytes = 4U + 8U + 2U + 4U;
    constexpr std::size_t opaqueHdrBytes = 8U;
    constexpr std::size_t depthCopyBytes = 4U + 4U;
    std::size_t traffic = pixels * gBufferBytes * samples;
    if (samples > 1U) {
        traffic += pixels * gBufferBytes * (samples + 1U);
    }
    traffic += pixels * (gBufferBytes + opaqueHdrBytes + depthCopyBytes);
    return traffic;
}

void Renderer::drawSelectionOutline(const std::vector<RenderItem>& items, const Camera& camera,
                                    std::uint64_t selected, bool cullBackFaces) {
    selectionOutline_->draw(*renderTarget_, items, camera, selected, cullBackFaces);
    stateCache_.invalidate();
}
void Renderer::clearBufferPreviews() {
    bufferPreviewTextures_.fill(0U);
    for (auto& target : bufferPreviewTargets_) target.reset();
}

bool Renderer::updateBufferPreviews(int width, int height) {
#ifdef IRIS_HAS_VULKAN
    if (vulkanRaster_ || vulkanPathTracer_) {
        clearBufferPreviews();
        return false;
    }
#endif
    if (activeRenderPath_ != RenderPath::Deferred || gBuffer_->framebuffer() == 0U) {
        clearBufferPreviews();
        return false;
    }
    // The inspection pass is outside scene rendering: restore all state it touches before ImGui.
    struct Restore {
        OpenGlStateCache& cache;
        RenderState state;
        GLint drawFbo{}, readFbo{}, viewport[4]{}, program{}, vao{}, active{}, textures[2]{}, pack{};
        GLboolean scissor{}, srgb{};
        GLenum alphaEquation{GL_FUNC_ADD};
        explicit Restore(OpenGlStateCache& c) : cache(c) {
            state.depthTest = glIsEnabled(GL_DEPTH_TEST) != 0;
            state.blend = glIsEnabled(GL_BLEND) != 0;
            state.cull = glIsEnabled(GL_CULL_FACE) != 0;
            GLboolean mask;
            glGetBooleanv(GL_DEPTH_WRITEMASK, &mask);
            state.depthWrite = mask != 0;
            auto get = [](GLenum key) {
                GLint v;
                glGetIntegerv(key, &v);
                return static_cast<GLenum>(v);
            };
            state.depthFunction = get(GL_DEPTH_FUNC);
            state.blendSourceRgb = get(GL_BLEND_SRC_RGB);
            state.blendDestinationRgb = get(GL_BLEND_DST_RGB);
            state.blendSourceAlpha = get(GL_BLEND_SRC_ALPHA);
            state.blendDestinationAlpha = get(GL_BLEND_DST_ALPHA);
            state.blendEquation = get(GL_BLEND_EQUATION_RGB);
            alphaEquation = get(GL_BLEND_EQUATION_ALPHA);
            state.cullFace = get(GL_CULL_FACE_MODE);
            state.frontFace = get(GL_FRONT_FACE);
            GLint modes[2];
            glGetIntegerv(GL_POLYGON_MODE, modes);
            state.polygonMode = static_cast<GLenum>(modes[0]);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
            glGetIntegerv(GL_VIEWPORT, viewport);
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
            glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
            scissor = glIsEnabled(GL_SCISSOR_TEST);
            srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
            for (int i = 0; i < 2; ++i) {
                glActiveTexture(GL_TEXTURE0 + i);
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &textures[i]);
            }
            glActiveTexture(GL_TEXTURE0);
        }
        ~Restore() {
            cache.invalidate();
            cache.apply(state);
            glBlendEquationSeparate(state.blendEquation, alphaEquation);
            cache.invalidate();
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
            glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
            glUseProgram(static_cast<GLuint>(program));
            glBindVertexArray(static_cast<GLuint>(vao));
            for (int i = 0; i < 2; ++i) {
                glActiveTexture(GL_TEXTURE0 + i);
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textures[i]));
            }
            glActiveTexture(static_cast<GLenum>(active));
            glPixelStorei(GL_PACK_ALIGNMENT, pack);
            if (scissor)
                glEnable(GL_SCISSOR_TEST);
            else
                glDisable(GL_SCISSOR_TEST);
            if (srgb)
                glEnable(GL_FRAMEBUFFER_SRGB);
            else
                glDisable(GL_FRAMEBUFFER_SRGB);
        }
    } restore(stateCache_);
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    if (!bufferPreviewShader_)
        bufferPreviewShader_ = std::make_unique<Shader>(shaderDirectory_ / "fullscreen.vert",
                                                        shaderDirectory_ / "buffer_preview.frag");
    const bool ssaoReady =
        std::find(activePassNames_.begin(), activePassNames_.end(), "SSAO") != activePassNames_.end();
    const std::array<unsigned int, 6> sources{
        gBuffer_->albedoTexture(), gBuffer_->normalTexture(), gBuffer_->materialTexture(),
        gBuffer_->depthTexture(),  gBuffer_->motionTexture(), ssaoReady ? ssaoRenderer_->texture() : 0U};
    RenderPassSequence sequence(width, height);
    for (std::size_t i = 0; i < sources.size(); ++i) {
        if (sources[i] == 0U) {
            bufferPreviewTextures_[i] = 0U;
            bufferPreviewTargets_[i].reset();
            continue;
        }
        if (!bufferPreviewTargets_[i]) bufferPreviewTargets_[i] = std::make_unique<RenderTarget>();
        bufferPreviewTargets_[i]->resize(width, height, 1);
        RenderPassContext context("Buffer visualization");
        context.inputs = {"Resolved G-buffer / SSAO"};
        context.outputs = {"Display PNG / UI preview"};
        context.viewportWidth = width;
        context.viewportHeight = height;
        context.state.depthTest = false;
        context.state.depthWrite = false;
        sequence.add(std::move(context), [&, i] {
            bufferPreviewTargets_[i]->bindFinal();
            glViewport(0, 0, width, height);
            bufferPreviewShader_->use();
            bufferPreviewShader_->setInt("uSource", 0);
            bufferPreviewShader_->setInt("uDepth", 1);
            bufferPreviewShader_->setInt("uMode", static_cast<int>(i));
            bufferPreviewShader_->setFloat("uNear", bufferPreviewNearPlane_);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, sources[i]);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, gBuffer_->depthTexture());
            glBindVertexArray(fullscreenVertexArray_);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            bufferPreviewTextures_[i] = bufferPreviewTargets_[i]->colorTexture();
        });
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    sequence.run([&](std::size_t, const RenderPassContext& context) {
        stateCache_.invalidate();
        stateCache_.apply(context.state);
    });
    return true;
}

bool Renderer::saveBufferPreviews(const std::filesystem::path& directory, std::string& error) {
    static constexpr std::array<const char*, 6> names{"albedo", "normal", "material", "depth", "motion", "ssao"};
    if (bufferPreviewTextures_[0] == 0U) {
        error = "No current Deferred buffers to export";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    GLint readFbo = 0, pack = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
    bool success = true;
    for (std::size_t i = 0; i < names.size() && success; ++i)
        if (bufferPreviewTextures_[i] != 0U)
            success = bufferPreviewTargets_[i]->savePng(directory / (std::string(names[i]) + ".png"), error);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
    glPixelStorei(GL_PACK_ALIGNMENT, pack);
    return success;
}
