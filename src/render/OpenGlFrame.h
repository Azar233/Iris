#pragma once
#include "render/Renderer.h"
#include "render/SceneDrawList.h"
#include "render/ShadowCascade.h"

inline float maximumMatrixDifference(const glm::mat4& left, const glm::mat4& right) {
    float difference = 0.0f;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            difference = std::max(difference, std::abs(left[column][row] - right[column][row]));
        }
    }
    return difference;
}
// Stack-owned for one synchronous pass sequence. All queued callbacks read the
// same prepared camera, visibility, lighting and history inputs.
struct Renderer::OpenGlFrame {
    const std::vector<RenderItem>& renderItems;
    const Camera& camera;
    const RendererSettings& settings;
    int width, height;
    bool deferredActive{}, gBufferDebugActive{}, temporalAaActive{}, ssaoActive{};
    bool resetTemporalHistory{}, hasVisibleItems{};
    glm::mat4 view{}, projection{}, currentViewProjection{};
    glm::vec3 lightDirection{};
    bool objectShadowsActive{}, coloredTransmissionActive{};
    std::size_t cascadeCount{};
    std::array<float, shadow::maximumCascadeCount> cascadeSplits{};
    std::array<glm::mat4, shadow::maximumCascadeCount> cascadeMatrices{};
    glm::mat4 lightViewProjection{};
    std::vector<std::pair<std::shared_ptr<const ModelData>, glm::mat4>> shadowCasters{};
    bool staticShadowCasters{true};

    struct InstanceBatch {
        const GpuModel* model{nullptr};
        glm::vec3 tint{1.0f};
        std::size_t lodLevel{0U};
        std::vector<glm::mat4> modelMatrices;
    };

    std::vector<InstanceBatch> instanceBatches{};
    std::vector<TransparentSortEntry> transparentDraws{};
    static constexpr std::size_t maximumLocalLights = 64;
    std::size_t localLightCount{};
    std::array<glm::vec4, maximumLocalLights> localLightPositionRadius{};
    std::array<glm::vec4, maximumLocalLights> localLightColorIntensity{};
    std::array<glm::vec4, maximumLocalLights> localLightDirectionOuter{};

    void prepareLocalLights();
    void bindLocalLights(Shader& targetShader) const;
    void bindCascadeSettings(Shader& targetShader) const;
};
