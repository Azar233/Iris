#include "render/OpenGlFrame.h"
#include "render/Camera.h"
#include "render/GpuModel.h"
#include "render/Shader.h"
#include "render/ShadowMap.h"
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include "render/RenderTarget.h"
void Renderer::sortTransparentDraws(OpenGlFrame& frame) {
    for (std::size_t itemIndex = 0; itemIndex < frame.renderItems.size(); ++itemIndex) {
        const RenderItem& item = frame.renderItems[itemIndex];
        if (!item.visible || item.model == nullptr) {
            continue;
        }
        for (std::size_t submeshIndex = 0; submeshIndex < item.model->transparentSubmeshCount(); ++submeshIndex) {
            const glm::vec3 worldCenter =
                glm::vec3(item.modelMatrix * glm::vec4(item.model->transparentSubmeshCenter(submeshIndex), 1.0f));
            frame.transparentDraws.push_back(TransparentSortEntry{itemIndex, submeshIndex, worldCenter});
        }
    }
    sortTransparentBackToFront(frame.transparentDraws, frame.camera.position());
}

void Renderer::drawTransparency(const OpenGlFrame& frame) {
    // Copy the opaque HDR result into a distinct output attachment. Future
    // transmissive materials can sample opaqueColorTexture/sceneDepthTexture
    // while drawing here without reading from the texture being written.
    renderTarget_->bindRefractiveScene();
    glViewport(0, 0, frame.width, frame.height);

    if (!frame.transparentDraws.empty() && !frame.gBufferDebugActive) {
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->opaqueColorTexture());
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->sceneDepthTexture());
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->glassFrontfaceDepthTexture());
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->glassBackfaceDepthTexture());
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->glassExitNormalTexture());
        glActiveTexture(GL_TEXTURE11);
        glBindTexture(GL_TEXTURE_2D, renderTarget_->glassObjectIdTexture());
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glPolygonMode(GL_FRONT_AND_BACK, frame.settings.wireframe ? GL_LINE : GL_FILL);
        bindSceneShader(frame);
        std::size_t capturedRenderItem = frame.renderItems.size();
        for (const TransparentSortEntry& draw : frame.transparentDraws) {
            const RenderItem& item = frame.renderItems[draw.renderItemIndex];
            const bool transmissive = frame.settings.transmissionEnabled &&
                                      item.model->transparentSubmeshIsTransmissive(draw.transparentSubmeshIndex);
            if (transmissive && capturedRenderItem != draw.renderItemIndex) {
                glViewport(0, 0, frame.width, frame.height);
                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE);
                glDisable(GL_CULL_FACE);
                glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                glassThicknessShader_->use();
                glassThicknessShader_->setMat4("uView", frame.view);
                glassThicknessShader_->setMat4("uProjection", frame.projection);
                glassThicknessShader_->setMat4("uModel", item.modelMatrix);
                glassThicknessShader_->setInt("uPassMode", 0);

                renderTarget_->bindGlassFrontfaceThickness();
                const std::array<float, 4> farClear{1.0e20f, 0.0f, 0.0f, 0.0f};
                glClearBufferfv(GL_COLOR, 0, farClear.data());
                glBlendEquation(GL_MIN);
                item.model->drawTransmissiveDepth(*glassThicknessShader_);

                renderTarget_->bindGlassBackfaceThickness();
                const std::array<float, 4> nearClear{0.0f, 0.0f, 0.0f, 0.0f};
                glClearBufferfv(GL_COLOR, 0, nearClear.data());
                glBlendEquation(GL_MAX);
                item.model->drawTransmissiveDepth(*glassThicknessShader_);

                glBlendEquation(GL_FUNC_ADD);
                glDisable(GL_BLEND);
                renderTarget_->bindGlassExitSurfaceData();
                const std::array<float, 4> invalidNormal{0.5f, 0.5f, 0.5f, 0.0f};
                const std::array<unsigned int, 4> noObject{0U, 0U, 0U, 0U};
                glClearBufferfv(GL_COLOR, 0, invalidNormal.data());
                glClearBufferuiv(GL_COLOR, 1, noObject.data());
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->glassBackfaceDepthTexture());
                glassThicknessShader_->setInt("uGlassBackfaceDepthTexture", 0);
                glassThicknessShader_->setInt("uPassMode", 1);
                glassThicknessShader_->setInt("uGlassObjectId", static_cast<int>(draw.renderItemIndex + 1U));
                item.model->drawTransmissiveDepth(*glassThicknessShader_);
                drawCallCount_ += item.model->transmissiveSubmeshCount() * 3U;

                renderTarget_->bindHdrSceneForOverlay();
                glActiveTexture(GL_TEXTURE5);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->opaqueColorTexture());
                glActiveTexture(GL_TEXTURE6);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->sceneDepthTexture());
                glActiveTexture(GL_TEXTURE8);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->glassFrontfaceDepthTexture());
                glActiveTexture(GL_TEXTURE9);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->glassBackfaceDepthTexture());
                glActiveTexture(GL_TEXTURE10);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->glassExitNormalTexture());
                glActiveTexture(GL_TEXTURE11);
                glBindTexture(GL_TEXTURE_2D, renderTarget_->glassObjectIdTexture());
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                glEnable(GL_BLEND);
                glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glPolygonMode(GL_FRONT_AND_BACK, frame.settings.wireframe ? GL_LINE : GL_FILL);
                bindSceneShader(frame);
                capturedRenderItem = draw.renderItemIndex;
            }
            shader_->setBool("uHasGlassBackfaceData", transmissive);
            shader_->setInt("uGlassObjectId", transmissive ? static_cast<int>(draw.renderItemIndex + 1U) : 0);
            shader_->setMat4("uModel", item.modelMatrix);
            item.model->drawTransparentSubmesh(*shader_, item.tint, draw.transparentSubmeshIndex,
                                               frame.settings.cullBackFaces);
            ++drawCallCount_;
        }
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE11);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}
