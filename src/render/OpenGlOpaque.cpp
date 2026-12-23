#include "render/OpenGlFrame.h"
#include "render/Camera.h"
#include "render/GpuModel.h"
#include "render/Shader.h"
#include "render/ShadowMap.h"
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include "render/EnvironmentMap.h"
#include "render/GBuffer.h"
#include "render/RenderTarget.h"
#include "render/SsaoRenderer.h"
#include <chrono>
#include <iterator>
namespace {
bool sameTint(const glm::vec3& left, const glm::vec3& right) {
    return glm::all(glm::equal(left, right));
}
} // namespace
void Renderer::prepareInstances(OpenGlFrame& frame) {
    submittedInstanceCount_ = 0U;
    visibleInstanceCount_ = 0U;
    culledInstanceCount_ = 0U;
    lodInstanceCounts_.fill(0U);
    renderedInstanceTriangleCount_ = 0U;
    const auto instancePreparationStart = std::chrono::steady_clock::now();
    const ViewFrustum viewFrustum = extractViewFrustum(frame.projection * frame.view);
    for (const RenderItem& item : frame.renderItems) {
        if (!item.visible || item.model == nullptr || !item.instanceCandidate) continue;
        ++submittedInstanceCount_;
        std::size_t lodLevel = 0U;
        if (frame.settings.instanceOptimizationEnabled) {
            const BoundingSphere worldBounds = transformBoundingSphere(
                BoundingSphere{item.model->boundsCenter(), item.model->boundsRadius()}, item.modelMatrix);
            if (frame.settings.frustumCullingEnabled && !intersectsViewFrustum(viewFrustum, worldBounds)) {
                ++culledInstanceCount_;
                continue;
            }
            if (frame.settings.lodSelectionEnabled) {
                const float projectedRadius = projectedSphereRadiusPixels(
                    worldBounds, frame.camera.position(), glm::radians(frame.camera.fieldOfView()), frame.height);
                lodLevel = selectLodLevel(projectedRadius, frame.settings.lodMediumThresholdPixels,
                                          frame.settings.lodHighThresholdPixels);
            }
            auto batch = std::find_if(frame.instanceBatches.begin(), frame.instanceBatches.end(),
                                      [&](const OpenGlFrame::InstanceBatch& candidate) {
                                          return candidate.model == item.model && candidate.lodLevel == lodLevel &&
                                                 sameTint(candidate.tint, item.tint);
                                      });
            if (batch == frame.instanceBatches.end()) {
                frame.instanceBatches.push_back(OpenGlFrame::InstanceBatch{item.model, item.tint, lodLevel, {}});
                batch = std::prev(frame.instanceBatches.end());
            }
            batch->modelMatrices.push_back(item.modelMatrix);
        }
        ++visibleInstanceCount_;
        ++lodInstanceCounts_[lodLevel];
        renderedInstanceTriangleCount_ += item.model->lodTriangleCount(lodLevel);
    }
    instancePreparationMilliseconds_ =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - instancePreparationStart)
            .count();
}

void Renderer::OpenGlFrame::prepareLocalLights() {
    localLightCount = std::min(settings.localLights.size(), maximumLocalLights);
    for (std::size_t index = 0; index < localLightCount; ++index) {
        const LocalLight& light = settings.localLights[index];
        const float radius = std::max(light.radius, 0.001f);
        localLightPositionRadius[index] =
            glm::vec4(light.position, light.type == LocalLightType::Spot ? -radius : radius);
        localLightColorIntensity[index] =
            glm::vec4(glm::max(light.color, glm::vec3(0.0f)), std::max(light.intensity, 0.0f));
        glm::vec3 direction = light.direction;
        if (glm::dot(direction, direction) < 1e-8f) {
            direction = glm::vec3(0.0f, -1.0f, 0.0f);
        }
        localLightDirectionOuter[index] =
            glm::vec4(glm::normalize(direction), std::clamp(light.outerConeCosine, -0.99f, 0.99f));
    }
}
void Renderer::OpenGlFrame::bindLocalLights(Shader& targetShader) const {
    targetShader.setInt("uLocalLightCount", static_cast<int>(localLightCount));
    if (localLightCount == 0U) return;
    targetShader.setVec4Array("uLocalLightPositionRadius[0]", localLightPositionRadius.data(), localLightCount);
    targetShader.setVec4Array("uLocalLightColorIntensity[0]", localLightColorIntensity.data(), localLightCount);
    targetShader.setVec4Array("uLocalLightDirectionOuter[0]", localLightDirectionOuter.data(), localLightCount);
}
void Renderer::OpenGlFrame::bindCascadeSettings(Shader& targetShader) const {
    targetShader.setMat4("uOpticsLightViewProjection", lightViewProjection);
    targetShader.setMat4Array("uLightViewProjection[0]", cascadeMatrices.data(), cascadeMatrices.size());
    targetShader.setInt("uShadowCascadeCount", static_cast<int>(cascadeCount));
    targetShader.setBool("uShadowCascadeDebugView", settings.shadowCascadeDebugView);
    targetShader.setFloatArray("uCascadeSplits[0]", cascadeSplits.data(), cascadeSplits.size());
}
void Renderer::bindSceneShader(const OpenGlFrame& frame) {
    shader_->use();
    shader_->setMat4("uView", frame.view);
    shader_->setMat4("uProjection", frame.projection);
    shader_->setMat4("uLightViewProjection", frame.lightViewProjection);
    frame.bindCascadeSettings(*shader_);
    shader_->setVec3("uLightDirection", frame.lightDirection);
    frame.bindLocalLights(*shader_);
    shader_->setVec3("uCameraPosition", frame.camera.position());
    shader_->setFloat("uAmbientStrength", frame.settings.ambientStrength);
    shader_->setFloat("uDiffuseStrength", frame.settings.diffuseStrength);
    shader_->setFloat("uSpecularStrength", frame.settings.specularStrength);
    shader_->setVec3("uLightColor", glm::vec3(1.0f));
    shader_->setFloat("uShininess", frame.settings.shininess);
    shader_->setBool("uNormalMappingEnabled", frame.settings.normalMapping);
    shader_->setBool("uPbrEnabled", frame.settings.pbrEnabled);
    shader_->setBool("uStylizedEnabled", false);
    shader_->setBool("uIblEnabled", frame.settings.iblEnabled);
    shader_->setBool("uShadowsEnabled", frame.objectShadowsActive);
    shader_->setBool("uColoredTransmissionShadowsEnabled", frame.coloredTransmissionActive);
    shader_->setBool("uCausticsEnabled", false);
    shader_->setBool("uTransmissionEnabled", frame.settings.transmissionEnabled);
    shader_->setFloat("uRefractionScale", frame.settings.refractionScale);
    shader_->setInt("uRefractionSteps", frame.settings.refractionSteps);
    shader_->setFloat("uVolumeThicknessScale", frame.settings.volumeThicknessScale);
    shader_->setBool("uVolumeGlassOverrideEnabled", frame.settings.volumeGlassOverrideEnabled);
    shader_->setFloat("uVolumeGlassTransmission", frame.settings.volumeGlassTransmission);
    shader_->setFloat("uVolumeGlassRoughness", frame.settings.volumeGlassRoughness);
    shader_->setVec3("uVolumeGlassAttenuationColor", frame.settings.volumeGlassAttenuationColor);
    shader_->setFloat("uVolumeGlassAttenuationDistance", frame.settings.volumeGlassAttenuationDistance);
    shader_->setBool("uGeometricThicknessEnabled", frame.settings.geometricThicknessEnabled);
    shader_->setBool("uTwoInterfaceRefractionEnabled", frame.settings.twoInterfaceRefractionEnabled);
    shader_->setBool("uDispersionEnabled", frame.settings.dispersionEnabled);
    shader_->setFloat("uDispersionStrength", frame.settings.dispersionStrength);
    shader_->setFloat("uIndexOfRefractionOverride", frame.settings.indexOfRefractionOverride);
    shader_->setInt("uGlassDebugView", static_cast<int>(frame.settings.glassDebugView));
    shader_->setFloat("uOpaqueColorMaxMip", static_cast<float>(renderTarget_->opaqueColorMaximumMipLevel()));
    shader_->setFloat("uEnvironmentIntensity", frame.settings.environmentIntensity);
    shader_->setFloat("uEnvironmentMaxMip", static_cast<float>(environmentMap_->maximumMipLevel()));
    shader_->setInt("uEnvironmentMap", 3);
    shader_->setInt("uShadowMap", 4);
    shader_->setInt("uOpaqueColorTexture", 5);
    shader_->setInt("uSceneDepthTexture", 6);
    shader_->setInt("uGlassFrontfaceDepthTexture", 8);
    shader_->setInt("uGlassBackfaceDepthTexture", 9);
    shader_->setInt("uGlassExitNormalTexture", 10);
    shader_->setInt("uGlassObjectIdTexture", 11);
    shader_->setInt("uIrradianceMap", 12);
    shader_->setInt("uPrefilteredEnvironmentMap", 13);
    shader_->setInt("uBrdfLut", 14);
    shader_->setInt("uCausticsMap", 15);
    shader_->setInt("uTransmissionShadowMap", 16);
    shader_->setBool("uHasGlassBackfaceData", false);
    shader_->setInt("uGlassObjectId", 0);
    environmentMap_->bind(3U);
    environmentMap_->bindIrradiance(12U);
    environmentMap_->bindPrefiltered(13U);
    environmentMap_->bindBrdfLut(14U);
    shadowMap_->bindTexture(4U);
    shadowMap_->bindTransmissionTexture(16U);
}

void Renderer::drawGrid(const OpenGlFrame& frame) {
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gridShader_->use();
    gridShader_->setMat4("uViewProjection", frame.currentViewProjection);
    gridShader_->setMat4("uInverseViewProjection", glm::inverse(frame.currentViewProjection));
    gridShader_->setVec3("uCamera", glm::vec3(glm::inverse(frame.view)[3]));
    glBindVertexArray(fullscreenVertexArray_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    ++drawCallCount_;
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

void Renderer::drawForwardOpaque(const OpenGlFrame& frame) {
    renderTarget_->bindOpaqueScene();
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(0, 0, frame.width, frame.height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(frame.settings.backgroundColor.r, frame.settings.backgroundColor.g,
                 frame.settings.backgroundColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (frame.settings.skyboxEnabled) {
        glDisable(GL_DEPTH_TEST);
        environmentMap_->draw(glm::inverse(frame.projection * frame.view), frame.camera.position(),
                              frame.settings.environmentIntensity);
        ++drawCallCount_;
        glEnable(GL_DEPTH_TEST);
    }
    if (frame.settings.showGrid) drawGrid(frame);

    if (frame.hasVisibleItems) {
        glPolygonMode(GL_FRONT_AND_BACK, frame.settings.wireframe ? GL_LINE : GL_FILL);
        bindSceneShader(frame);
        for (const RenderItem& item : frame.renderItems) {
            if (!item.visible || item.model == nullptr) {
                continue;
            }
            if (frame.settings.instanceOptimizationEnabled && item.instanceCandidate) continue;

            shader_->setMat4("uModel", item.modelMatrix);
            const auto modelToClip = frame.currentViewProjection * item.modelMatrix;
            drawCallCount_ += item.model->drawOpaque(*shader_, item.tint, frame.settings.cullBackFaces,
                                                     frame.settings.frustumCullingEnabled ? &modelToClip : nullptr,
                                                     &rasterVisibility_);
        }
        for (const OpenGlFrame::InstanceBatch& batch : frame.instanceBatches) {
            batch.model->drawOpaqueInstanced(*shader_, batch.tint, batch.modelMatrices, batch.lodLevel,
                                             frame.settings.cullBackFaces);
            drawCallCount_ += batch.model->opaqueSubmeshCount();
        }
    }

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_CULL_FACE);
    renderTarget_->resolveOpaqueScene();
}

void Renderer::drawGBuffer(const OpenGlFrame& frame) {
    gBuffer_->bindForGeometry();
    glViewport(0, 0, frame.width, frame.height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    const std::array<float, 4> clearAlbedo{0.0f, 0.0f, 0.0f, 0.0f};
    const std::array<float, 4> clearNormal{0.5f, 0.5f, 1.0f, 0.0f};
    const std::array<float, 4> clearMaterial{0.0f, 1.0f, 0.0f, 0.0f};
    const std::array<float, 4> clearMotion{0.0f, 0.0f, 0.0f, 0.0f};
    glClearBufferfv(GL_COLOR, 0, clearAlbedo.data());
    glClearBufferfv(GL_COLOR, 1, clearNormal.data());
    glClearBufferfv(GL_COLOR, 2, clearMaterial.data());
    glClearBufferfv(GL_COLOR, 3, clearMotion.data());
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glPolygonMode(GL_FRONT_AND_BACK, frame.settings.wireframe ? GL_LINE : GL_FILL);

    gBufferShader_->use();
    gBufferShader_->setMat4("uView", frame.view);
    gBufferShader_->setMat4("uProjection", frame.projection);
    gBufferShader_->setMat4("uCurrentViewProjection", frame.currentViewProjection);
    gBufferShader_->setMat4("uPreviousViewProjection",
                            previousViewProjectionValid_ ? previousViewProjection_ : frame.currentViewProjection);
    gBufferShader_->setBool("uNormalMappingEnabled", frame.settings.normalMapping);
    for (const RenderItem& item : frame.renderItems) {
        if (!item.visible || item.model == nullptr) continue;
        if (frame.settings.instanceOptimizationEnabled && item.instanceCandidate) continue;
        gBufferShader_->setMat4("uModel", item.modelMatrix);
        gBufferShader_->setMat4("uPreviousModel", item.previousModelMatrix);
        const bool transformMoved = maximumMatrixDifference(item.modelMatrix, item.previousModelMatrix) > 1.0e-6f;
        gBufferShader_->setBool("uMotionHistoryValid",
                                item.motionHistoryValid && (transformMoved || item.model->hasSkinningMotion()));
        const auto modelToClip = frame.currentViewProjection * item.modelMatrix;
        drawCallCount_ += item.model->drawOpaque(*gBufferShader_, item.tint, frame.settings.cullBackFaces,
                                                 frame.settings.frustumCullingEnabled ? &modelToClip : nullptr,
                                                 &rasterVisibility_);
    }
    for (const OpenGlFrame::InstanceBatch& batch : frame.instanceBatches) {
        gBufferShader_->setBool("uMotionHistoryValid", false);
        gBufferShader_->setMat4("uPreviousModel", glm::mat4(1.0f));
        batch.model->drawOpaqueInstanced(*gBufferShader_, batch.tint, batch.modelMatrices, batch.lodLevel,
                                         frame.settings.cullBackFaces);
        drawCallCount_ += batch.model->opaqueSubmeshCount();
    }
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_CULL_FACE);
    gBuffer_->resolve();
}

void Renderer::drawSsao(const OpenGlFrame& frame) {
    ssaoRenderer_->render(*gBuffer_, frame.view, frame.projection, frame.settings.ssaoRadius,
                          frame.settings.ssaoBias, frame.settings.ssaoStrength, frame.width, frame.height);
    drawCallCount_ += 2U;
}

void Renderer::drawDeferredLighting(const OpenGlFrame& frame) {
    renderTarget_->bindDeferredOpaqueScene(gBuffer_->framebuffer());
    glViewport(0, 0, frame.width, frame.height);
    glClearColor(frame.settings.backgroundColor.r, frame.settings.backgroundColor.g,
                 frame.settings.backgroundColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (frame.settings.skyboxEnabled && !frame.gBufferDebugActive) {
        glDisable(GL_DEPTH_TEST);
        environmentMap_->draw(glm::inverse(frame.projection * frame.view), frame.camera.position(),
                              frame.settings.environmentIntensity);
        ++drawCallCount_;
    }

    deferredLightingShader_->use();
    deferredLightingShader_->setInt("uGAlbedo", 0);
    deferredLightingShader_->setInt("uGNormal", 1);
    deferredLightingShader_->setInt("uGMaterial", 2);
    deferredLightingShader_->setInt("uGDepth", 3);
    deferredLightingShader_->setInt("uIrradianceMap", 4);
    deferredLightingShader_->setInt("uPrefilteredEnvironmentMap", 5);
    deferredLightingShader_->setInt("uBrdfLut", 6);
    deferredLightingShader_->setInt("uShadowMap", 7);
    deferredLightingShader_->setInt("uTransmissionShadowMap", 8);
    deferredLightingShader_->setInt("uCausticsMap", 9);
    deferredLightingShader_->setInt("uSsao", 10);
    deferredLightingShader_->setBool("uSsaoEnabled", frame.ssaoActive);
    deferredLightingShader_->setBool("uSkinningDebugActive", frame.settings.skinningDebugView != 0);
    deferredLightingShader_->setMat4("uInverseViewProjection", glm::inverse(frame.projection * frame.view));
    // The G-buffer depth debug view linearises with the camera's own planes.
    deferredLightingShader_->setFloat("uCameraNearPlane", frame.camera.nearPlane());
    deferredLightingShader_->setFloat("uCameraFarPlane", frame.camera.farPlane());
    deferredLightingShader_->setMat4("uLightViewProjection", frame.lightViewProjection);
    frame.bindCascadeSettings(*deferredLightingShader_);
    deferredLightingShader_->setVec3("uCameraPosition", frame.camera.position());
    deferredLightingShader_->setVec3("uCameraForward", frame.camera.forwardDirection());
    deferredLightingShader_->setVec3("uLightDirection", frame.lightDirection);
    frame.bindLocalLights(*deferredLightingShader_);
    deferredLightingShader_->setFloat("uAmbientStrength", frame.settings.ambientStrength);
    deferredLightingShader_->setFloat("uDiffuseStrength", frame.settings.diffuseStrength);
    deferredLightingShader_->setFloat("uSpecularStrength", frame.settings.specularStrength);
    deferredLightingShader_->setVec3("uLightColor", glm::vec3(1.0f));
    deferredLightingShader_->setFloat("uShininess", frame.settings.shininess);
    deferredLightingShader_->setFloat("uEnvironmentIntensity", frame.settings.environmentIntensity);
    deferredLightingShader_->setFloat("uEnvironmentMaxMip", static_cast<float>(environmentMap_->maximumMipLevel()));
    deferredLightingShader_->setBool("uPbrEnabled", frame.settings.pbrEnabled);
    deferredLightingShader_->setBool("uStylizedEnabled", false);
    deferredLightingShader_->setBool("uIblEnabled", frame.settings.iblEnabled);
    deferredLightingShader_->setBool("uShadowsEnabled", frame.objectShadowsActive);
    deferredLightingShader_->setBool("uColoredTransmissionShadowsEnabled", frame.coloredTransmissionActive);
    deferredLightingShader_->setBool("uCausticsEnabled", false);
    deferredLightingShader_->setInt("uGBufferDebugView", static_cast<int>(frame.settings.gBufferDebugView));
    gBuffer_->bindTextures(0U, 1U, 2U, 3U);
    environmentMap_->bindIrradiance(4U);
    environmentMap_->bindPrefiltered(5U);
    environmentMap_->bindBrdfLut(6U);
    shadowMap_->bindTexture(7U);
    shadowMap_->bindTransmissionTexture(8U);
    ssaoRenderer_->bindTexture(10U);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(fullscreenVertexArray_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    ++drawCallCount_;

    if (!frame.gBufferDebugActive && frame.settings.showGrid) drawGrid(frame);
    renderTarget_->finalizeOpaqueScene();
}
