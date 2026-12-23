#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include "app/EditorDomain.h"
#include <glm/gtc/matrix_transform.hpp>
#include "asset/BuiltinModels.h"
#include "optics/PrismOptics.h"

void Application::resetObjectTransform() {
    modelPosition_ = glm::vec3(0.0f);
    modelRotationDegrees_ = glm::vec3(0.0f);
    modelScale_ = 1.0f;
}

void Application::rebuildLocalLights() {
    static constexpr std::array<int, 3> tierCounts{8, 32, 64};
    static constexpr std::array<glm::vec3, 8> palette{
        glm::vec3(1.00f, 0.18f, 0.10f), glm::vec3(1.00f, 0.52f, 0.08f), glm::vec3(0.95f, 0.88f, 0.22f),
        glm::vec3(0.18f, 0.90f, 0.42f), glm::vec3(0.10f, 0.62f, 1.00f), glm::vec3(0.30f, 0.24f, 1.00f),
        glm::vec3(0.76f, 0.18f, 1.00f), glm::vec3(1.00f, 0.18f, 0.58f)};
    const int count = tierCounts[static_cast<std::size_t>(std::clamp(localLightTierIndex_, 0, 2))];
    const int columns = count == 8 ? 4 : 8;
    const int rows = count / columns;
    rendererSettings_.localLights.clear();
    rendererSettings_.localLights.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        const int column = index % columns;
        const int row = index / columns;
        const float x = -3.15f + 6.30f * static_cast<float>(column) / static_cast<float>(std::max(columns - 1, 1));
        const float z = -3.15f + 6.30f * static_cast<float>(row) / static_cast<float>(std::max(rows - 1, 1));
        const bool spot = (column + row) % 2 != 0;
        LocalLight light;
        light.type = spot ? LocalLightType::Spot : LocalLightType::Point;
        light.position = glm::vec3(x, spot ? 1.85f : 0.22f + 0.12f * static_cast<float>(index % 3), z);
        light.radius = spot ? 4.3f : 2.8f;
        light.color = palette[static_cast<std::size_t>(index) % palette.size()];
        light.intensity = spot ? 18.0f : 11.0f;
        light.direction =
            spot ? glm::normalize(glm::vec3(-x * 0.10f, -1.75f, -z * 0.10f)) : glm::vec3(0.0f, -1.0f, 0.0f);
        light.outerConeCosine = 0.82f;
        rendererSettings_.localLights.push_back(light);
    }
}

void Application::activateLightStressPreset(bool loadFixture) {

    instanceStressDemoEnabled_ = false;
    rendererSettings_.instanceOptimizationEnabled = false;
    lightStressDemoEnabled_ = true;
    glassVolumeDemoEnabled_ = false;
    glassCausticsDemoEnabled_ = false;
    autoRotate_ = false;
    showGroundPlane_ = true;
    showComparisonObject_ = false;
    modelPosition_ = glm::vec3(0.0f);
    modelRotationDegrees_ = glm::vec3(0.0f);
    modelScale_ = 1.0f;
    groundOffset_ = -0.72f;
    groundColor_ = glm::vec3(0.10f, 0.115f, 0.14f);
    rendererSettings_.showGrid = false;
    rendererSettings_.showAxes = false;
    rendererSettings_.backgroundColor = glm::vec3(0.0025f, 0.0035f, 0.0060f);
    rendererSettings_.skyboxEnabled = false;
    rendererSettings_.pbrEnabled = true;
    rendererSettings_.iblEnabled = true;
    rendererSettings_.environmentIntensity = 0.08f;
    rendererSettings_.ambientStrength = 0.015f;
    rendererSettings_.diffuseStrength = 1.0f;
    rendererSettings_.shadowsEnabled = false;
    rendererSettings_.coloredTransmissionShadowsEnabled = false;
    rendererSettings_.causticsEnabled = false;
    rendererSettings_.transmissionEnabled = false;
    rendererSettings_.toneMapping = true;
    rendererSettings_.bloom = true;
    rendererSettings_.exposure = 1.0f;
    rendererSettings_.bloomThreshold = 0.85f;
    rendererSettings_.bloomIntensity = 0.10f;
    rebuildLocalLights();
    camera_.setOrbitPose(glm::vec3(0.0f, -0.40f, 0.0f), 42.0f, 30.0f, 10.5f, 48.0f);
    statusMessage_ = "Local light stress: 100 objects, " + std::to_string(rendererSettings_.localLights.size()) +
                     " point/spot lights";
    if (loadFixture) {
        loadModel(sourceRoot_ / "assets" / "models" / "cube.obj");
    }
}

void Application::activateInstanceStressPreset(bool loadFixture) {

    lightStressDemoEnabled_ = false;
    instanceStressDemoEnabled_ = true;
    glassVolumeDemoEnabled_ = false;
    glassCausticsDemoEnabled_ = false;
    rendererSettings_.localLights.clear();
    if (loadFixture) rendererSettings_.instanceOptimizationEnabled = true;
    autoRotate_ = false;
    showGroundPlane_ = false;
    showComparisonObject_ = false;
    modelPosition_ = glm::vec3(0.0f);
    modelRotationDegrees_ = glm::vec3(0.0f);
    modelScale_ = 1.0f;
    rendererSettings_.showGrid = false;
    rendererSettings_.showAxes = false;
    rendererSettings_.backgroundColor = glm::vec3(0.008f, 0.011f, 0.018f);
    rendererSettings_.skyboxEnabled = false;
    rendererSettings_.pbrEnabled = true;
    rendererSettings_.iblEnabled = true;
    rendererSettings_.environmentIntensity = 0.16f;
    rendererSettings_.ambientStrength = 0.035f;
    rendererSettings_.diffuseStrength = 1.0f;
    rendererSettings_.shadowsEnabled = false;
    rendererSettings_.coloredTransmissionShadowsEnabled = false;
    rendererSettings_.causticsEnabled = false;
    rendererSettings_.transmissionEnabled = false;
    rendererSettings_.toneMapping = true;
    rendererSettings_.bloom = false;
    rendererSettings_.lodMediumThresholdPixels = 7.0f;
    rendererSettings_.lodHighThresholdPixels = 14.0f;
    camera_.setOrbitPose(glm::vec3(0.0f), 38.0f, 28.0f, 34.0f, 46.0f);
    statusMessage_ = rendererSettings_.instanceOptimizationEnabled
                         ? "Instance stress: 2,500 spheres with batching, frustum culling, and LOD"
                         : "Instance stress baseline: 2,500 independent sphere submissions";
    if (loadFixture) {
        loadModel(sourceRoot_ / "assets" / "models" / "sphere.obj");
    }
}

void Application::activateGlassCausticsPreset() {
    lightStressDemoEnabled_ = false;
    instanceStressDemoEnabled_ = false;
    rendererSettings_.instanceOptimizationEnabled = false;
    rendererSettings_.localLights.clear();
    glassCausticsDemoEnabled_ = true;
    volumeGlassPreset_ = VolumeGlassPreset::Crystal;
    if (!loadModel(sourceRoot_ / "assets" / "models" / "glass_volume_sphere.gltf")) {
        glassCausticsDemoEnabled_ = false;
    }
}

void Application::applyVolumeGlassPreset(VolumeGlassPreset preset) {
    volumeGlassPreset_ = preset;
    rendererSettings_.volumeGlassOverrideEnabled = true;
    rendererSettings_.volumeGlassTransmission = 1.0f;
    rendererSettings_.dispersionEnabled = true;

    switch (preset) {
        case VolumeGlassPreset::Clear:
            rendererSettings_.volumeGlassAttenuationColor = glm::vec3(1.0f);
            rendererSettings_.volumeGlassAttenuationDistance = 8.0f;
            rendererSettings_.volumeGlassRoughness = 0.04f;
            rendererSettings_.dispersionStrength = 0.0f;
            break;
        case VolumeGlassPreset::Olive:
            rendererSettings_.volumeGlassAttenuationColor = glm::vec3(0.68f, 0.86f, 0.22f);
            rendererSettings_.volumeGlassAttenuationDistance = 0.85f;
            rendererSettings_.volumeGlassRoughness = 0.06f;
            rendererSettings_.dispersionStrength = 0.0f;
            break;
        case VolumeGlassPreset::Amber:
            rendererSettings_.volumeGlassAttenuationColor = glm::vec3(1.0f, 0.48f, 0.12f);
            rendererSettings_.volumeGlassAttenuationDistance = 0.72f;
            rendererSettings_.volumeGlassRoughness = 0.08f;
            rendererSettings_.dispersionStrength = 0.0f;
            break;
        case VolumeGlassPreset::Crystal:
            rendererSettings_.volumeGlassAttenuationColor = glm::vec3(0.78f, 0.92f, 1.0f);
            rendererSettings_.volumeGlassAttenuationDistance = 2.0f;
            rendererSettings_.volumeGlassRoughness = 0.06f;
            rendererSettings_.dispersionStrength = 2.0f;
            break;
    }
}

void Application::rebuildSceneEntities() {
    stressEntities_.clear();
    editedEntities_.clear();
    scene_.clear();
    primaryEntity_ = invalidSceneEntityId;
    comparisonEntity_ = invalidSceneEntityId;
    backdropEntity_ = invalidSceneEntityId;
    groundEntity_ = invalidSceneEntityId;
    selectedSceneEntity_ = invalidSceneEntityId;
    foundationDemoEntities_.clear();
    if (model_ != nullptr) {
        const std::string name = currentModelPath_.empty() ? "Model" : currentModelPath_.filename().string();
        const std::string resource = currentModelPath_.generic_u8string();
        primaryEntity_ = scene_.createEntity(name, model_->sourceData(), resource);
        comparisonEntity_ = scene_.createEntity("Comparison instance", model_->sourceData(), resource);
        selectedSceneEntity_ = primaryEntity_;
        if (sceneFoundationDemoEnabled_) {
            for (int index = 0; index < 9; ++index) {
                foundationDemoEntities_.push_back(scene_.createEntity(
                    "Shared scene instance " + std::to_string(index + 2), model_->sourceData(), resource));
            }
        }
    }
    if (glassBackdropModel_ != nullptr) {
        backdropEntity_ = scene_.createEntity("Glass checkerboard backdrop", glassBackdropModel_->sourceData(),
                                              builtinGlassBackdropResource);
    }
    if (groundModel_ != nullptr) {
        groundEntity_ =
            scene_.createEntity("Ground receiver", groundModel_->sourceData(), builtinGroundResource);
    }
}

void Application::syncSceneEntities(const glm::mat4& normalization) {
    if (loadedSceneDocument_) {
        scene_.updateWorldTransforms();
        return;
    }
    if (SceneEntity* primary = scene_.find(primaryEntity_); primary && !editedEntities_.count(primaryEntity_)) {
        primary->model = model_->sourceData();
        primary->transform.translation = modelPosition_;
        primary->transform.rotationDegrees = modelRotationDegrees_;
        primary->transform.scale = glm::vec3(modelScale_);
        primary->transform.assetTransform = normalization;
        primary->tint = rendererSettings_.baseColor;
        primary->enabledByPreset =
            !lightStressDemoEnabled_ && !instanceStressDemoEnabled_ && (!prismDemoEnabled_ || prismModelVisible_);
        primary->castsShadow = true;
    }
    if (SceneEntity* comparison = scene_.find(comparisonEntity_);
        comparison && !editedEntities_.count(comparisonEntity_)) {
        comparison->model = model_->sourceData();
        comparison->transform.translation =
            modelPosition_ +
            (glassVolumeDemoEnabled_ ? glm::vec3(0.92f, 0.0f, 0.0f) : glm::vec3(0.95f, 0.0f, 0.35f));
        comparison->transform.rotationDegrees =
            glassVolumeDemoEnabled_ ? glm::vec3(0.0f) : glm::vec3(0.0f, -28.0f, 0.0f);
        comparison->transform.scale = glm::vec3(modelScale_ * (glassVolumeDemoEnabled_ ? 0.88f : 0.50f));
        comparison->transform.assetTransform = normalization;
        comparison->tint = glassVolumeDemoEnabled_ ? glm::vec3(1.0f) : glm::vec3(0.72f, 0.82f, 1.0f);
        comparison->enabledByPreset =
            showComparisonObject_ && !lightStressDemoEnabled_ && !instanceStressDemoEnabled_;
        comparison->castsShadow = true;
    }
    static constexpr std::array<glm::vec3, 6> foundationTints{
        glm::vec3(0.90f, 0.38f, 0.28f), glm::vec3(0.94f, 0.68f, 0.24f), glm::vec3(0.36f, 0.78f, 0.46f),
        glm::vec3(0.28f, 0.62f, 0.92f), glm::vec3(0.54f, 0.40f, 0.90f), glm::vec3(0.88f, 0.34f, 0.68f)};
    for (std::size_t index = 0; index < foundationDemoEntities_.size(); ++index) {
        if (SceneEntity* entity = scene_.find(foundationDemoEntities_[index]);
            entity && !editedEntities_.count(entity->id)) {
            const int slot = static_cast<int>(index) + 1;
            entity->model = model_->sourceData();
            entity->transform.translation =
                glm::vec3(-3.0f + static_cast<float>(slot % 5) * 1.5f, 0.0f, slot < 5 ? -1.05f : 1.05f);
            entity->transform.rotationDegrees = glm::vec3(0.0f, static_cast<float>(slot * 23), 0.0f);
            entity->transform.scale = glm::vec3(0.82f);
            entity->transform.assetTransform = normalization;
            entity->tint = foundationTints[index % foundationTints.size()];
            entity->enabledByPreset = sceneFoundationDemoEnabled_;
            entity->castsShadow = false;
            entity->instanceCandidate = false;
        }
    }
    if (SceneEntity* backdrop = scene_.find(backdropEntity_); backdrop && !editedEntities_.count(backdropEntity_)) {
        backdrop->model = glassBackdropModel_->sourceData();
        backdrop->transform = SceneTransform{};
        backdrop->enabledByPreset = glassVolumeDemoEnabled_ && !glassCausticsDemoEnabled_;
        backdrop->castsShadow = false;
    }
    if (SceneEntity* ground = scene_.find(groundEntity_); ground && !editedEntities_.count(groundEntity_)) {
        ground->model = groundModel_->sourceData();
        ground->transform = SceneTransform{};
        ground->transform.translation =
            glm::vec3(modelPosition_.x, modelPosition_.y + groundOffset_ * modelScale_, modelPosition_.z);
        ground->tint = groundColor_;
        ground->enabledByPreset = showGroundPlane_;
        ground->castsShadow = false;
    }
    scene_.updateWorldTransforms();
}

void Application::materializeStressEntities(std::vector<RenderItem>& items) {
    // Benchmark mode keeps its original synthetic submission path.
    if (stressEntities_.empty()) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto id = scene_.createEntity("Stress object " + std::to_string(i + 1), items[i].asset);
            stressEntities_.push_back(id);
            auto* entity = scene_.find(id);
            if (items[i].model == model_.get()) {
                entity->modelResource = currentModelPath_.generic_u8string();
            } else {
                const auto source = std::find_if(
                    scene_.entities().begin(), scene_.entities().end(), [&](const SceneEntity& candidate) {
                        return candidate.model == items[i].asset && !candidate.modelResource.empty();
                    });
                if (source != scene_.entities().end()) entity->modelResource = source->modelResource;
            }
            const auto& matrix = items[i].modelMatrix;
            entity->transform.translation = glm::vec3(matrix[3]);
            entity->transform.scale =
                glm::vec3(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])),
                          glm::length(glm::vec3(matrix[2])));
            const glm::mat3 rotation{glm::vec3(matrix[0]) / entity->transform.scale.x,
                                     glm::vec3(matrix[1]) / entity->transform.scale.y,
                                     glm::vec3(matrix[2]) / entity->transform.scale.z};
            entity->transform.rotationDegrees = glm::degrees(glm::eulerAngles(glm::quat_cast(rotation)));
            entity->tint = items[i].tint;
            entity->castsShadow = items[i].castsShadow;
            entity->instanceCandidate = items[i].instanceCandidate;
        }
    }
    scene_.updateWorldTransforms();
    items.clear();
    for (auto id : stressEntities_) {
        const auto* entity = scene_.find(id);
        if (!entity || !entity->visible) continue;
        items.push_back(RenderItem{gpuModelFor(entity->model.get()), entity->worldTransform, entity->tint, true, entity->castsShadow,
                                   entity->instanceCandidate, id, entity->previousWorldTransform,
                                   entity->motionHistoryValid, entity->shaderMaterial, entity->model});
    }
}

std::vector<RenderItem> Application::prepareRenderItems() {
    const glm::mat4 normalization = glm::scale(glm::mat4(1.0f), glm::vec3(modelNormalizationScale_)) *
                                    glm::translate(glm::mat4(1.0f), -modelCenter_);
    std::vector<RenderItem> renderItems;
    scene_.beginFrame();
    syncSceneEntities(normalization);

    if (model_ != nullptr && instanceStressDemoEnabled_) {
        static constexpr std::array<glm::vec3, 6> instanceTints{
            glm::vec3(0.82f, 0.34f, 0.22f), glm::vec3(0.86f, 0.62f, 0.20f), glm::vec3(0.30f, 0.72f, 0.42f),
            glm::vec3(0.20f, 0.54f, 0.86f), glm::vec3(0.48f, 0.32f, 0.82f), glm::vec3(0.78f, 0.28f, 0.60f)};
        constexpr int instanceColumns = 50;
        constexpr int instanceRows = 50;
        for (int row = 0; row < instanceRows; ++row) {
            for (int column = 0; column < instanceColumns; ++column) {
                const int index = row * instanceColumns + column;
                const glm::vec3 position(-17.15f + static_cast<float>(column) * 0.70f,
                                         -0.25f + 0.08f * static_cast<float>((row + column) % 4),
                                         -17.15f + static_cast<float>(row) * 0.70f);
                glm::mat4 instanceMatrix = glm::translate(glm::mat4(1.0f), position);
                instanceMatrix = glm::rotate(instanceMatrix, glm::radians(static_cast<float>((index * 29) % 360)),
                                             glm::vec3(0.0f, 1.0f, 0.0f));
                instanceMatrix = glm::scale(instanceMatrix, glm::vec3(0.22f));
                instanceMatrix *= normalization;
                renderItems.push_back(RenderItem{
                    model_.get(), instanceMatrix,
                    instanceTints[static_cast<std::size_t>(index) % instanceTints.size()], true, false, true});
                renderItems.back().asset = model_->sourceData();
            }
        }
    } else if (model_ != nullptr && lightStressDemoEnabled_) {
        static constexpr std::array<glm::vec3, 6> instanceTints{
            glm::vec3(0.95f, 0.36f, 0.24f), glm::vec3(0.96f, 0.70f, 0.24f), glm::vec3(0.42f, 0.86f, 0.48f),
            glm::vec3(0.22f, 0.68f, 0.96f), glm::vec3(0.52f, 0.38f, 0.94f), glm::vec3(0.92f, 0.32f, 0.70f)};
        constexpr int instanceColumns = 10;
        constexpr int instanceRows = 10;
        for (int row = 0; row < instanceRows; ++row) {
            for (int column = 0; column < instanceColumns; ++column) {
                const int index = row * instanceColumns + column;
                const glm::vec3 position(-3.24f + static_cast<float>(column) * 0.72f, groundOffset_ + 0.25f,
                                         -3.24f + static_cast<float>(row) * 0.72f);
                glm::mat4 instanceMatrix = glm::translate(glm::mat4(1.0f), position);
                instanceMatrix = glm::rotate(instanceMatrix, glm::radians(static_cast<float>((index * 29) % 360)),
                                             glm::vec3(0.0f, 1.0f, 0.0f));
                instanceMatrix =
                    glm::rotate(instanceMatrix, glm::radians(static_cast<float>((row + column) % 3) * 7.0f),
                                glm::vec3(1.0f, 0.0f, 0.0f));
                instanceMatrix = glm::scale(instanceMatrix, glm::vec3(0.36f));
                instanceMatrix *= normalization;
                renderItems.push_back(
                    RenderItem{model_.get(), instanceMatrix,
                               instanceTints[static_cast<std::size_t>(index) % instanceTints.size()], true, false});
                renderItems.back().asset = model_->sourceData();
            }
        }
    }
    if (!benchmarkMode_ && (lightStressDemoEnabled_ || instanceStressDemoEnabled_))
        materializeStressEntities(renderItems);
    if (!lightStressDemoEnabled_ && !instanceStressDemoEnabled_) {
        renderItems = buildRenderItems();
    }
    return renderItems;
}
