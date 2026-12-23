#include "render/OpenGlFrame.h"
#include "render/Camera.h"
#include "render/GpuModel.h"
#include "render/Shader.h"
#include "render/ShadowMap.h"
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
void Renderer::prepareShadows(OpenGlFrame& frame) {
    glm::vec3 sceneCenter(0.0f);
    glm::vec3 sceneMinimum(0.0f);
    glm::vec3 sceneMaximum(0.0f);
    bool hasShadowCasters = false;
    for (const RenderItem& item : frame.renderItems) {
        if (!item.visible || item.model == nullptr) {
            continue;
        }
        frame.hasVisibleItems = true;
        if (!item.castsShadow) continue;
        const glm::vec3 itemCenter = glm::vec3(item.modelMatrix * glm::vec4(item.model->boundsCenter(), 1.0f));
        const float maximumScale =
            std::max({glm::length(glm::vec3(item.modelMatrix[0])), glm::length(glm::vec3(item.modelMatrix[1])),
                      glm::length(glm::vec3(item.modelMatrix[2]))});
        const glm::vec3 itemRadius(item.model->boundsRadius() * maximumScale);
        if (!hasShadowCasters) {
            sceneCenter = itemCenter;
            sceneMinimum = itemCenter - itemRadius;
            sceneMaximum = itemCenter + itemRadius;
            hasShadowCasters = true;
        } else {
            sceneMinimum = glm::min(sceneMinimum, itemCenter - itemRadius);
            sceneMaximum = glm::max(sceneMaximum, itemCenter + itemRadius);
        }
    }
    if (hasShadowCasters) {
        sceneCenter = (sceneMinimum + sceneMaximum) * 0.5f;
    }
    // Empty scenes and noncasting receivers have no object occlusion to query.
    // Skip cascade rendering and sampling until a visible caster is present.
    frame.objectShadowsActive = frame.settings.shadowsEnabled && hasShadowCasters;
    frame.coloredTransmissionActive = frame.objectShadowsActive &&
                                      frame.settings.coloredTransmissionShadowsEnabled &&
                                      frame.settings.transmissionEnabled;
    // Fit the light around actual shadow casters in world space. Large receivers
    // such as the noncasting seabed must not move the light eye or waste depth range.
    const float sceneRadius = hasShadowCasters ? glm::length(sceneMaximum - sceneMinimum) * 0.5f : 0.0f;
    const float shadowRange = std::clamp(sceneRadius * 1.2f, 1.0e-3f, std::max(frame.camera.farPlane(), 1.0e-3f));
    const float shadowFar =
        hasShadowCasters ? std::clamp(glm::distance(frame.camera.position(), sceneCenter) + shadowRange * 4.0f,
                                      frame.camera.nearPlane(), frame.camera.farPlane())
                         : frame.camera.farPlane();
    // Cascaded shadow fitting. The light view is shared by every cascade so the per-cascade boxes are
    // expressed in one frame, and it is anchored to the scene rather than to the camera so it does not
    // move when the camera does. Only the orthographic projection differs per cascade.
    shadow::CameraFrustum shadowCamera;
    shadowCamera.origin = frame.camera.position();
    shadowCamera.forward = frame.camera.forwardDirection();
    shadowCamera.right = frame.camera.rightDirection();
    shadowCamera.up = frame.camera.upDirection();
    shadowCamera.nearPlane = frame.camera.nearPlane();
    shadowCamera.farPlane = frame.camera.farPlane();
    shadowCamera.fieldOfViewDegrees = frame.camera.fieldOfView();
    shadowCamera.aspectRatio = static_cast<float>(frame.width) / static_cast<float>(std::max(frame.height, 1));

    frame.cascadeCount = static_cast<std::size_t>(
        std::clamp(frame.settings.shadowCascadeCount, 1, static_cast<int>(shadow::maximumCascadeCount)));
    frame.cascadeSplits = shadow::splitDistances(frame.camera.nearPlane(), shadowFar, frame.cascadeCount,
                                                 frame.settings.shadowCascadeSplitLambda);
    const float shadowViewRange = shadowRange;
    const glm::mat4 sharedLightView = shadow::buildLightView(sceneCenter, -frame.lightDirection, shadowViewRange);
    std::array<shadow::CascadeFit, shadow::maximumCascadeCount> cascades;
    for (std::size_t index = 0U; index < frame.cascadeCount; ++index) {
        cascades[index] =
            shadow::fitCascade(shadow::subFrustumCorners(shadowCamera, frame.cascadeSplits[index]), sharedLightView,
                               shadowViewRange, frame.cascadeSplits[index], shadowMap_->resolution());
    }
    // Transmission uses a fixed light projection independent of the cascade extents.
    glm::vec3 legacyLightUp(0.0f, 1.0f, 0.0f);
    if (std::abs(glm::dot(frame.lightDirection, legacyLightUp)) > 0.96f) {
        legacyLightUp = glm::vec3(0.0f, 0.0f, 1.0f);
    }
    frame.lightViewProjection = glm::ortho(-4.0f, 4.0f, -4.0f, 4.0f, 0.1f, 16.0f) *
                                glm::lookAt(sceneCenter - frame.lightDirection * 6.0f, sceneCenter, legacyLightUp);
    // Cascade metadata shared by the forward and deferred paths. Both shaders declare the same
    // fixed-size arrays, so one binding pair serves both and cannot drift apart.
    for (std::size_t index = 0U; index < shadow::maximumCascadeCount; ++index) {
        // Unused layers repeat the last fitted cascade rather than staying identity: a shader that
        // read one by mistake would then project into a real box instead of a degenerate one, which
        // is far harder to notice.
        frame.cascadeMatrices[index] = index < frame.cascadeCount
                                           ? cascades[index].lightViewProjection
                                           : cascades[frame.cascadeCount - 1U].lightViewProjection;
    }
    if (frame.objectShadowsActive)
        for (const auto& item : frame.renderItems) {
            if (!item.visible || !item.castsShadow || !item.model) continue;
            frame.shadowCasters.emplace_back(item.asset, item.modelMatrix);
            frame.staticShadowCasters &= !item.model->hasSkinning();
        }
    shadowDepthReused_ =
        frame.objectShadowsActive && frame.staticShadowCasters && shadowDepthCacheValid_ &&
        !std::getenv("IRIS_SHADOW_CACHE_DISABLE") && shadowCacheCulling_ == frame.settings.frustumCullingEnabled &&
        shadowCacheShaderRevision_ == shadowShader_->revision() && shadowCacheCascadeCount_ == frame.cascadeCount &&
        shadowCacheCamera_ == frame.currentViewProjection && shadowCacheLight_ == frame.lightDirection &&
        shadowCacheMatrices_ == frame.cascadeMatrices && shadowCacheCasters_ == frame.shadowCasters;
    // Commit only after the complete pass sequence succeeds. Dynamic/skinned
    // casters redraw rather than relying on bind-pose keys or approximate hashes.
    if (!shadowDepthReused_) shadowDepthCacheValid_ = false;
}

void Renderer::drawShadowMaps(const OpenGlFrame& frame) {
    glViewport(0, 0, shadowMap_->resolution(), shadowMap_->resolution());
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    // Use the light-facing surface as the caster depth. Front-face culling
    // records the far side of a partially submerged solid, which can be
    // below the water receiver and make its shadow disappear entirely.
    glCullFace(GL_BACK);
    for (std::size_t cascade = 0U; cascade < frame.cascadeCount; ++cascade) {
        shadowMap_->bindForWriting(cascade);
        glClear(GL_DEPTH_BUFFER_BIT);
        shadowShader_->use();
        shadowShader_->setMat4("uLightViewProjection", frame.cascadeMatrices[cascade]);
        for (const RenderItem& item : frame.renderItems) {
            if (!item.visible || !item.castsShadow || item.model == nullptr) {
                continue;
            }
            shadowShader_->setMat4("uModel", item.modelMatrix);
            const auto modelToClip = frame.cascadeMatrices[cascade] * item.modelMatrix;
            drawCallCount_ +=
                item.model->drawDepth(*shadowShader_, frame.settings.frustumCullingEnabled ? &modelToClip : nullptr,
                                      &shadowVisibility_[cascade]);
        }
    }
    glCullFace(GL_BACK);
    glDisable(GL_CULL_FACE);
}

void Renderer::drawTransmissionShadow(const OpenGlFrame& frame) {
    shadowMap_->bindTransmissionForWriting();
    glViewport(0, 0, shadowMap_->resolution(), shadowMap_->resolution());
    const std::array<float, 4> white{1.0f, 1.0f, 1.0f, 1.0f};
    glClearBufferfv(GL_COLOR, 0, white.data());
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ZERO, GL_SRC_COLOR);
    transmissionShadowShader_->use();
    transmissionShadowShader_->setMat4("uLightViewProjection", frame.lightViewProjection);
    transmissionShadowShader_->setFloat("uVolumeThicknessScale", frame.settings.volumeThicknessScale);
    transmissionShadowShader_->setBool("uVolumeGlassOverrideEnabled", frame.settings.volumeGlassOverrideEnabled);
    transmissionShadowShader_->setFloat("uVolumeGlassTransmission", frame.settings.volumeGlassTransmission);
    transmissionShadowShader_->setVec3("uVolumeGlassAttenuationColor", frame.settings.volumeGlassAttenuationColor);
    transmissionShadowShader_->setFloat("uVolumeGlassAttenuationDistance",
                                        frame.settings.volumeGlassAttenuationDistance);
    for (const RenderItem& item : frame.renderItems) {
        if (!item.visible || !item.castsShadow || item.model == nullptr) continue;
        transmissionShadowShader_->setMat4("uModel", item.modelMatrix);
        item.model->drawTransmissive(*transmissionShadowShader_, item.tint);
        drawCallCount_ += item.model->transmissiveSubmeshCount();
    }
    glDisable(GL_BLEND);
}
