#pragma once

#include <string>
#include <vector>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "optics/Atmosphere.h"
#include "optics/PrismOptics.h"
#include "scene/Light.h"
#include "scene/LegacyWaterSettings.h"
#include "scene/LegacyRenderSettings.h"

enum class GlassDebugView {
    Final = 0,
    Reflection = 1,
    Refraction = 2,
    IndexOfRefraction = 3,
    RefractedUv = 4,
    Thickness = 5,
    Transmittance = 6,
    RgbDispersion = 7,
    BackfaceThickness = 8,
    ExitSurfaceNormal = 9,
    ObjectId = 10,
    Caustics = 11,
    TransmissionShadow = 12
};

enum class CausticsMode { Projector = 0, LightSpace = 1 };

enum class RenderPath { Forward = 0, Deferred = 1 };

enum class ShadingMode { PhysicallyBased = 0, Stylized = 1 };

enum class StylizedDebugView {
    Final = 0,
    LightingBands = 1,
    Rim = 2,
    Outline = 3,
    Dither = 4,
    Fog = 5,
    ColorGrading = 6
};

enum class StylizedColorGradingLut { CleanToon = 0, Painterly = 1, NightAurora = 2 };

enum class StylizedPreset { Custom = 0, CleanToon = 1, Painterly = 2, NightAurora = 3 };

enum class GBufferDebugView {
    Final = 0,
    Albedo = 1,
    EncodedNormal = 2,
    MetallicRoughness = 3,
    Depth = 4,
    Ssao = 5
};

struct EnscapeCubeSettings {
    bool cubeEnabled{true};
    bool noiseReduction{false};
    float waveHeight{0.6f};
    float waveFrequency{0.16f};
    float waveChoppiness{4.0f};
    float waveSpeed{0.8f};
    float cloudCoverage{1.0f};
    float reflectionStrength{1.0f};
    float underwaterClarity{1.0f};
    float sunAzimuthDegrees{143.1301f};
    float sunElevationDegrees{24.2277f};
    float bloomStrength{1.0f};
    float exposure{1.0f};
};

struct RendererSettings {
    // Workspace/Job backend choice, not a second persisted scene setting.
    bool vulkanRaster{false};
    bool vulkanPathTraced{false};
    int gpuPathTracingSpp{64}, gpuPathTracingDepth{6}, gpuPathTracingSeed{1};
    bool gpuSpatialDenoise{false};
    bool gpuTemporalDenoise{false};

    // Scene and lighting
    glm::vec3 backgroundColor{0.055f, 0.065f, 0.085f};
    glm::vec3 baseColor{1.0f};
    glm::vec3 lightDirection{-0.45f, -0.8f, -0.35f};
    float ambientStrength{0.18f};
    float diffuseStrength{0.92f};
    float specularStrength{0.28f};
    float shininess{48.0f};

    // Rasterization
    int msaaSamples{4};
    RenderPath renderPath{RenderPath::Forward};
    GBufferDebugView gBufferDebugView{GBufferDebugView::Final};
    std::vector<LocalLight> localLights;
    bool wireframe{false};
    bool cullBackFaces{false};
    bool normalMapping{true};
    bool showGrid{true};
    bool showAxes{true};
    bool pbrEnabled{true};

    // Environment and shadows
    bool iblEnabled{true};
    bool shadowsEnabled{true};
    bool vulkanRayQueryShadows{false};
    bool vulkanShadowDebug{false};
    // Cascaded directional shadows. 1 cascade with the default split reproduces a single orthographic
    // box, which is the compatibility fallback for scenes written before cascades existed.
    int shadowCascadeCount{3};
    // Blend between uniform (0) and logarithmic (1) split spacing. The practical value leans
    // logarithmic because the near cascade is what runs out of resolution first.
    float shadowCascadeSplitLambda{0.75f};
    // Diagnostic palette showing which cascade receives each visible surface.
    bool shadowCascadeDebugView{false};
    bool coloredTransmissionShadowsEnabled{true};
    bool transmissionEnabled{true};
    bool skyboxEnabled{true};
    int environmentPreset{0}; // 0: partly cloudy, 1: overcast, 2: clear
    bool toneMapping{true};
    bool bloom{true};
    float environmentIntensity{0.55f};

    // Glass transmission
    float refractionScale{0.18f};
    int refractionSteps{12};
    float volumeThicknessScale{1.0f};
    bool geometricThicknessEnabled{true};
    bool twoInterfaceRefractionEnabled{true};
    bool volumeGlassOverrideEnabled{false};
    float volumeGlassTransmission{1.0f};
    float volumeGlassRoughness{0.06f};
    glm::vec3 volumeGlassAttenuationColor{0.68f, 0.86f, 0.22f};
    float volumeGlassAttenuationDistance{0.85f};
    bool dispersionEnabled{true};
    float dispersionStrength{0.0f};
    GlassDebugView glassDebugView{GlassDebugView::Final};

    // Display and bloom
    float exposure{1.0f};
    float bloomThreshold{1.0f};
    float bloomIntensity{0.12f};
    float indexOfRefractionOverride{0.0f};

    // Visibility and instancing
    bool instanceOptimizationEnabled{false};
    bool frustumCullingEnabled{true};
    bool lodSelectionEnabled{true};
    float lodMediumThresholdPixels{12.0f};
    float lodHighThresholdPixels{32.0f};

    // Screen-space effects
    bool ssaoEnabled{false};
    float ssaoRadius{0.55f};
    float ssaoBias{0.025f};
    float ssaoStrength{1.35f};
    bool temporalAaEnabled{false};
    float temporalHistoryWeight{0.9f};
    int temporalDebugView{0};
    int skinningDebugView{0};
    bool shaderHotReloadEnabled{true};

    // Inactive fields retained for old scene documents. SceneCapabilities rejects
    // requests for retired workflows before any backend allocates resources.
    iris::RenderPluginConfiguration renderPlugins;
    iris::RenderPluginParameterStore renderPluginValues;
    std::string legacyPluginParametersJson;
    std::string shaderSceneResource;
    std::vector<ModuleParameterOverride> shaderSceneParameters;
    std::string enscapeShaderSceneResource;
    bool enscapeCubeShaderEnabled{false};
    EnscapeCubeSettings enscapeCube;
    ShadingMode shadingMode{ShadingMode::PhysicallyBased};
    StylizedPreset stylizedPreset{StylizedPreset::Custom};
    int stylizedBandCount{3};
    float stylizedBandSoftness{0.04f};
    float stylizedSpecularSize{0.18f};
    float stylizedSpecularSoftness{0.03f};
    float stylizedRimWidth{0.32f};
    float stylizedRimSoftness{0.08f};
    float stylizedRimIntensity{0.65f};
    glm::vec3 stylizedShadowTint{0.16f, 0.22f, 0.38f};
    glm::vec3 stylizedRimColor{0.62f, 0.82f, 1.0f};
    bool stylizedOutlineEnabled{true};
    float stylizedOutlineWidth{1.5f};
    float stylizedOutlineDepthThreshold{0.025f};
    float stylizedOutlineNormalThreshold{0.25f};
    glm::vec3 stylizedOutlineColor{0.025f, 0.035f, 0.055f};
    bool stylizedDitherEnabled{false};
    float stylizedDitherStrength{0.65f};
    bool stylizedHeightFogEnabled{false};
    float stylizedHeightFogDensity{0.16f};
    float stylizedHeightFogBaseHeight{-0.75f};
    float stylizedHeightFogFalloff{1.25f};
    glm::vec3 stylizedHeightFogColor{0.32f, 0.42f, 0.58f};
    bool stylizedColorGradingEnabled{false};
    StylizedColorGradingLut stylizedColorGradingLut{StylizedColorGradingLut::CleanToon};
    float stylizedColorGradingStrength{1.0f};
    StylizedDebugView stylizedDebugView{StylizedDebugView::Final};
    WaterSettings water;
    atmosphere::AtmosphereParameters atmosphere;
    bool causticsEnabled{false};
    CausticsMode causticsMode{CausticsMode::LightSpace};
    float causticsStrength{1.8f};
    float causticsScale{1.0f};
    glm::vec3 causticsDirection{0.0f};
    float causticsSharpness{0.72f};
    bool causticsAnimated{false};
    float causticsAnimationPhase{0.0f};
    float causticsReceiverPlaneY{-0.72f};
    bool showPrismIncidentBeam{false};
    bool prismOpticalPathValid{false};
    bool prismTotalInternalReflection{false};
    SpectralBeamData prismSpectrum;
    float prismBeamOutputLength{2.4f};
    float prismBeamWidth{0.045f};
    float prismBeamIntensity{5.0f};
    float prismBeamEdgeSoftness{0.65f};
    float prismBeamBloomContribution{0.35f};
    glm::vec3 prismBeamWhitePoint{1.0f};
    bool showPrismOpticalPathDebug{false};
    iris::ShaderSceneHistoryPolicy shaderSceneHistory;
    int shaderSceneSeed{0};
    glm::vec4 shaderSceneMouse{0};
};
