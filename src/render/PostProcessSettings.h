#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

class RenderTarget;
class Shader;

struct PostProcessSettings {
    bool toneMapping{true};
    bool bloom{true};
    bool encodeSrgb{true};
    float exposure{1.0f};
    float bloomThreshold{1.0f};
    float bloomIntensity{0.12f};
    bool temporalAa{false};
    int temporalDebugView{0};
    bool resetTemporalHistory{false};
    float temporalHistoryWeight{0.9f};
    unsigned int depthTexture{0};
    unsigned int objectMotionTexture{0};
    glm::mat4 inverseCurrentViewProjection{1.0f};
    glm::mat4 previousViewProjection{1.0f};
};
