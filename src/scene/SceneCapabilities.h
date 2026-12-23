#pragma once
#include "render/RendererSettings.h"
#include <string>

inline bool validateCoreRendererSettings(const RendererSettings& settings, std::string& error) {
    const char* feature = nullptr;
    if (settings.enscapeCubeShaderEnabled) feature = "Enscape";
    else if (!settings.shaderSceneResource.empty() || !settings.enscapeShaderSceneResource.empty()) feature = "ShaderScene packages";
    else if (settings.shadingMode != ShadingMode::PhysicallyBased) feature = "NPR";
    else if (settings.water.enabled) feature = "procedural water";
    else if (settings.atmosphere.enabled) feature = "procedural atmosphere/clouds";
    else if (settings.causticsEnabled) feature = "caustics demonstration";
    else if (settings.showPrismIncidentBeam || settings.showPrismOpticalPathDebug) feature = "spectral prism demonstration";
    if (feature) { error = std::string("Removed peripheral feature: ") + feature + "; original input retained"; return false; }
    for (const auto& entry : settings.renderPlugins) {
        if (entry.enabled && entry.id != "iris.postprocess") {
            error = "Removed render plugin: " + entry.id; return false;
        }
        if (!entry.enabled && entry.id == "iris.postprocess") {
            error = "Legacy configuration disables required core postprocess"; return false;
        }
    }
    error.clear(); return true;
}
