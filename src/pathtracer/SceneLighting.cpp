#include "pathtracer/SceneSnapshotCapture.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include <glm/geometric.hpp>

#include "scene/SceneCapabilities.h"
#include "render/RendererSettings.h"

namespace pathtracer {
namespace {

std::filesystem::path environmentResourcePath(int preset) {
    const std::filesystem::path relative = std::filesystem::path("assets") / "environments"
        / (preset == 1 ? "overcast_soil_puresky_2k.exr"
            : preset == 2 ? "kloofendal_43d_clear_puresky_2k.exr"
            : "kloofendal_48d_partly_cloudy_puresky_4k.exr");
    std::vector<std::filesystem::path> roots;
#ifdef _WIN32
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
        static_cast<DWORD>(executable.size()));
    if (length > 0 && length < executable.size()) {
        executable.resize(length);
        roots.push_back(std::filesystem::path(executable).parent_path());
    }
#endif
    roots.push_back(std::filesystem::current_path());
#ifdef MYRENDERER_SOURCE_DIR
    roots.emplace_back(MYRENDERER_SOURCE_DIR);
#endif
    for (const auto& root : roots) {
        // Once a runtime asset root is selected, a missing preset must not be
        // silently supplied by a different checkout or installation.
        if (std::filesystem::is_directory(root / "assets" / "environments")) {
            return std::filesystem::absolute(root / relative).lexically_normal();
        }
    }
    return std::filesystem::absolute(relative).lexically_normal();
}

} // namespace

SceneSnapshotLighting captureSceneLighting(const RendererSettings& settings, float /*cameraHeight*/) {
    std::string capabilityError;
    if (!validateCoreRendererSettings(settings, capabilityError)) throw std::runtime_error(capabilityError);
    SceneSnapshotLighting lighting;
    const float directionLengthSquared = glm::dot(settings.lightDirection, settings.lightDirection);
    lighting.directional.direction = directionLengthSquared > 1.0e-12f
        ? glm::normalize(settings.lightDirection)
        : glm::vec3(0.0f, -1.0f, 0.0f);
    lighting.directional.radiance = glm::vec3(std::max(settings.diffuseStrength, 0.0f));
    lighting.environment.backgroundColor = settings.backgroundColor;
    lighting.environment.intensity = std::max(settings.environmentIntensity, 0.0f);
    lighting.environment.visibleToCamera = settings.skyboxEnabled;
    lighting.environment.sourceName = settings.iblEnabled
        ? "Active renderer environment"
        : "Background color";
    if (settings.iblEnabled) {
        lighting.environment.sourcePath = environmentResourcePath(settings.environmentPreset);
    }
    lighting.localLights.reserve(settings.localLights.size());
    for (const LocalLight& source : settings.localLights) {
        SnapshotLocalLight light;
        light.type = source.type == LocalLightType::Spot
            ? SnapshotLocalLightType::Spot
            : SnapshotLocalLightType::Point;
        light.position = source.position;
        const float localDirectionLengthSquared = glm::dot(source.direction, source.direction);
        light.direction = localDirectionLengthSquared > 1.0e-12f
            ? glm::normalize(source.direction)
            : glm::vec3(0.0f, -1.0f, 0.0f);
        light.radiance = source.color * std::max(source.intensity, 0.0f);
        light.radius = std::max(source.radius, 0.0f);
        light.outerConeCosine = source.outerConeCosine;
        lighting.localLights.push_back(light);
    }
    return lighting;
}

} // namespace pathtracer
