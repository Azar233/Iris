#pragma once
#include "render/ShaderSourceMap.h"
#include "vulkan/VulkanRaster.h"
#include "vulkan/VulkanPathTracer.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "render/RendererSettings.h"
#include "render/OpenGlStateCache.h"
#include "render/RenderPassSequence.h"
#include "render/RenderItem.h"

struct ModelData;
class Camera;
class SelectionOutline;
class EnvironmentMap;
class GBuffer;
class GpuModel;
class PostProcessor;
class RenderTarget;
class Shader;
class ShadowMap;
class SsaoRenderer;
class TextureCache;

struct GpuPassTiming {
    std::string name;
    double milliseconds{0.0};
    double latestMilliseconds{0.0};
    std::size_t measurementSerial{0};
};

class Renderer {
  public:
    Renderer(const std::filesystem::path& vertexShaderPath, const std::filesystem::path& fragmentShaderPath);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void render(const std::vector<RenderItem>& renderItems, const Camera& camera, const RendererSettings& settings,
                int width, int height);

    void drawSelectionOutline(const std::vector<RenderItem>& items, const Camera& camera, std::uint64_t selected,
                              bool cullBackFaces);
    unsigned int colorTexture() const;
    const iris::vulkan::RasterStatistics& vulkanStatistics() const { return vulkanStatistics_; }
    // Read-only visualizations of this frame's Deferred attachments (no lighting re-render).
    bool updateBufferPreviews(int width, int height);
    void clearBufferPreviews();
    const std::array<unsigned int, 6>& bufferPreviewTextures() const { return bufferPreviewTextures_; }
    bool saveBufferPreviews(const std::filesystem::path& directory, std::string& error);
    bool saveScreenshot(const std::filesystem::path& path, std::string& error) const;
    bool saveEditorScreenshot(const std::filesystem::path& path, int width, int height, std::string& error) const;
    int activeMsaaSamples() const;
    void invalidateTemporalHistory();
    const pathtracer::RenderImage* gpuPathTracedImage() const;
    const pathtracer::RenderImage* gpuSpatialImage() const;
    const pathtracer::RenderImage* gpuAccumulatedImage() const;
    std::optional<unsigned> gpuPathTracedSamples() const;
    void setTemporalFrame(int frame, int framesPerSecond);
    const iris::vulkan::TemporalGuideFrame* gpuTemporalGuides() const;
    bool hasGpuFrameTime() const { return hasGpuFrameTime_; }
    double gpuFrameTimeMilliseconds() const { return gpuFrameTimeMilliseconds_; }
    double latestGpuFrameMeasurementMilliseconds() const { return latestGpuFrameMeasurementMilliseconds_; }
    std::size_t gpuFrameMeasurementSerial() const { return gpuFrameMeasurementSerial_; }
    bool hasPrismBeamGpuTime() const { return hasPrismBeamGpuTime_; }
    double prismBeamGpuTimeMilliseconds() const { return prismBeamGpuTimeMilliseconds_; }
    double latestPrismBeamMeasurementMilliseconds() const { return latestPrismBeamMeasurementMilliseconds_; }
    std::size_t prismBeamMeasurementSerial() const { return prismBeamMeasurementSerial_; }
    bool hasCausticsGpuTime() const { return hasCausticsGpuTime_; }
    double causticsGpuTimeMilliseconds() const { return causticsGpuTimeMilliseconds_; }
    double latestCausticsMeasurementMilliseconds() const { return latestCausticsMeasurementMilliseconds_; }
    std::size_t causticsMeasurementSerial() const { return causticsMeasurementSerial_; }
    bool shadowDepthReused() const { return shadowDepthReused_; }
    const RasterVisibilityStatistics& rasterVisibility() const { return rasterVisibility_; }
    const std::array<RasterVisibilityStatistics, 4>& shadowVisibility() const { return shadowVisibility_; }
    std::size_t drawCallCount() const { return drawCallCount_; }
    std::size_t submittedInstanceCount() const { return submittedInstanceCount_; }
    std::size_t visibleInstanceCount() const { return visibleInstanceCount_; }
    std::size_t culledInstanceCount() const { return culledInstanceCount_; }
    const std::array<std::size_t, 3>& lodInstanceCounts() const { return lodInstanceCounts_; }
    std::size_t renderedInstanceTriangleCount() const { return renderedInstanceTriangleCount_; }
    double instancePreparationMilliseconds() const { return instancePreparationMilliseconds_; }
    const std::vector<std::string>& activePassNames() const { return activePassNames_; }
    const std::vector<RenderPassContext>& activePassContexts() const { return activePassContexts_; }
    const std::vector<GpuPassTiming>& gpuPassTimings() const { return gpuPassTimings_; }
    const std::vector<std::pair<std::string, double>>& cpuPassTimings() const { return cpuPassTimings_; }
    int shadowResolution() const;
    int renderWidth() const;
    int renderHeight() const;
    std::size_t estimatedRenderMemoryBytes() const;
    std::size_t estimatedOpaqueTrafficBytesPerFrame() const;
    // Wall time of the last analytic-sky environment rebuild, so the editor can state the real cost
    // of a cloud or sun edit instead of guessing at it.
    double environmentBuildMilliseconds() const;
    TextureCache& textureCache();
    const std::string& shaderReloadStatus() const { return shaderReloadStatus_; }
    const std::vector<ShaderSourceDiagnostic>& shaderReloadDiagnostics() const { return shaderReloadDiagnostics_; }
    bool shaderReloadFailed() const { return shaderReloadFailed_; }
    std::uint64_t shaderSceneRevision() const { return shaderSceneRevision_; }
    bool reloadShaderResources(bool retryPending = false, const RendererSettings* settings = nullptr);
    const std::string& pluginResourceStatus() const { return pluginResourceStatus_; }
    std::size_t historyInvalidationRevision() const { return historyInvalidationRevision_; }

    const WaterSettings& renderedWaterSettings() const { return renderedWaterSettings_; }

  private:
    struct OpenGlFrame;
    std::size_t beginGpuTiming();
    void executePasses(const RenderPassSequence& sequence, std::size_t timingQuery);
    void prepareShadows(OpenGlFrame& frame);
    void drawShadowMaps(const OpenGlFrame& frame);
    void drawTransmissionShadow(const OpenGlFrame& frame);
    void prepareInstances(OpenGlFrame& frame);
    void bindSceneShader(const OpenGlFrame& frame);
    void drawGrid(const OpenGlFrame& frame);
    void drawForwardOpaque(const OpenGlFrame& frame);
    void drawGBuffer(const OpenGlFrame& frame);
    void drawSsao(const OpenGlFrame& frame);
    void drawDeferredLighting(const OpenGlFrame& frame);
    void sortTransparentDraws(OpenGlFrame& frame);
    void drawTransparency(const OpenGlFrame& frame);
    void prepareCamera(OpenGlFrame& frame);
    void drawPostProcessing(const OpenGlFrame& frame);
    void commitFrameHistory(OpenGlFrame& frame);
    void renderVulkan(const std::vector<RenderItem>&, const Camera&, const RendererSettings&, int, int);
    iris::vulkan::RasterStatistics vulkanStatistics_;
    int gpuTemporalFrame_{0}, gpuTemporalFps_{30};
#ifdef IRIS_HAS_VULKAN
    std::unique_ptr<iris::vulkan::VulkanRaster> vulkanRaster_;
    std::unique_ptr<iris::vulkan::VulkanPathTracer> vulkanPathTracer_;
    std::string vulkanPathTracingKey_;
    std::string vulkanPathTracingNonDirectionalKey_;
    bool vulkanPathTracingInputPending_{false};
    std::uint64_t vulkanBackendGeneration_{0};
#endif
    WaterSettings renderedWaterSettings_{};
    int builtEnvironmentPreset_{0};
    std::unique_ptr<Shader> shader_;
    std::filesystem::path shaderDirectory_;
    std::unique_ptr<Shader> gridShader_;
    std::unique_ptr<SelectionOutline> selectionOutline_;
    std::unique_ptr<EnvironmentMap> environmentMap_;
    std::unique_ptr<GBuffer> gBuffer_;
    std::unique_ptr<Shader> bufferPreviewShader_;
    std::array<std::unique_ptr<RenderTarget>, 6> bufferPreviewTargets_;
    std::array<unsigned int, 6> bufferPreviewTextures_{};
    float bufferPreviewNearPlane_{0.05f};
    std::unique_ptr<ShadowMap> shadowMap_;
    std::unique_ptr<SsaoRenderer> ssaoRenderer_;
    std::unique_ptr<Shader> shadowShader_;
    std::unique_ptr<Shader> transmissionShadowShader_;
    std::unique_ptr<Shader> glassThicknessShader_;
    std::unique_ptr<Shader> gBufferShader_;
    std::unique_ptr<Shader> deferredLightingShader_;
    std::unique_ptr<PostProcessor> postProcessor_;
    std::unique_ptr<RenderTarget> renderTarget_;
    std::unique_ptr<TextureCache> textureCache_;
    unsigned int fullscreenVertexArray_{0};
    std::array<unsigned int, 4> timingQueries_{};
    std::array<bool, 4> timingQueryPending_{};
    std::array<unsigned int, 4> beamStartQueries_{};
    std::array<unsigned int, 4> beamEndQueries_{};
    std::array<bool, 4> beamTimingPending_{};
    std::array<unsigned int, 4> causticsStartQueries_{};
    std::array<unsigned int, 4> causticsEndQueries_{};
    std::array<bool, 4> causticsTimingPending_{};
    static constexpr std::size_t maxProfiledPasses_ = 16U;
    static constexpr std::size_t passTimingRingSize_ = 4U;
    std::array<unsigned int, maxProfiledPasses_ * passTimingRingSize_> passStartQueries_{};
    std::array<unsigned int, maxProfiledPasses_ * passTimingRingSize_> passEndQueries_{};
    std::array<bool, maxProfiledPasses_ * passTimingRingSize_> passTimingPending_{};
    std::array<std::string, maxProfiledPasses_ * passTimingRingSize_> passTimingNames_{};
    std::array<std::size_t, maxProfiledPasses_> nextPassTimingRing_{};
    std::size_t nextTimingQuery_{0};
    std::size_t nextBeamTimingQuery_{0};
    std::size_t nextCausticsTimingQuery_{0};
    double gpuFrameTimeMilliseconds_{0.0};
    double prismBeamGpuTimeMilliseconds_{0.0};
    double causticsGpuTimeMilliseconds_{0.0};
    double latestGpuFrameMeasurementMilliseconds_{0.0};
    double latestPrismBeamMeasurementMilliseconds_{0.0};
    double latestCausticsMeasurementMilliseconds_{0.0};
    std::size_t gpuFrameMeasurementSerial_{0};
    std::size_t prismBeamMeasurementSerial_{0};
    std::size_t causticsMeasurementSerial_{0};
    bool shadowDepthReused_{false}, shadowDepthCacheValid_{false}, shadowCacheCulling_{false};
    std::size_t shadowCacheCascadeCount_{0}, shadowCacheShaderRevision_{0};
    glm::mat4 shadowCacheCamera_{1.0f};
    glm::vec3 shadowCacheLight_{0.0f};
    std::array<glm::mat4, 4> shadowCacheMatrices_{};
    std::vector<std::pair<std::shared_ptr<const ModelData>, glm::mat4>> shadowCacheCasters_;
    RasterVisibilityStatistics rasterVisibility_;
    std::array<RasterVisibilityStatistics, 4> shadowVisibility_{};
    std::size_t drawCallCount_{0};
    std::size_t submittedInstanceCount_{0};
    std::size_t visibleInstanceCount_{0};
    std::size_t culledInstanceCount_{0};
    std::array<std::size_t, 3> lodInstanceCounts_{};
    std::size_t renderedInstanceTriangleCount_{0};
    double instancePreparationMilliseconds_{0.0};
    bool hasGpuFrameTime_{false};
    bool hasPrismBeamGpuTime_{false};
    bool hasCausticsGpuTime_{false};
    std::vector<std::string> activePassNames_;
    std::vector<RenderPassContext> activePassContexts_;
    std::vector<GpuPassTiming> gpuPassTimings_;
    std::vector<std::pair<std::string, double>> cpuPassTimings_;
    RenderPath activeRenderPath_{RenderPath::Forward};
    glm::mat4 previousViewProjection_{1.0f};
    std::size_t temporalFrameIndex_{0U};
    int lastTemporalWidth_{0};
    int lastTemporalHeight_{0};
    bool previousViewProjectionValid_{false};
    bool lastTemporalAaEnabled_{false};
    std::size_t shaderReloadPollFrame_{0U};
    std::string shaderReloadStatus_{"Watching shader files"};
    std::vector<ShaderSourceDiagnostic> shaderReloadDiagnostics_;
    bool shaderReloadFailed_{false};
    RendererSettings shaderSceneReloadSettings_;
    std::uint64_t shaderSceneRevision_{0};
    std::string pluginResourceStatus_;
    std::size_t historyInvalidationRevision_{0};
    OpenGlStateCache stateCache_;
};
