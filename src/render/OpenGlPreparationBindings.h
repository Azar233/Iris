#pragma once

#include <array>
#include <vector>
#include <glad/gl.h>

// Restore borrowed context bindings after candidate resource preparation, including failure.
class OpenGlPreparationBindings {
public:
    OpenGlPreparationBindings() {
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active_); glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao_);
        glGetIntegerv(GL_CURRENT_PROGRAM,&program_); glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw_);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read_); glGetIntegerv(GL_RENDERBUFFER_BINDING,&renderbuffer_);
        glGetIntegerv(GL_UNPACK_ALIGNMENT,&unpack_); glGetIntegerv(GL_PACK_ALIGNMENT,&pack_);
        glGetIntegerv(GL_VIEWPORT,viewport_.data());
        GLint units=0; glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        textures_.resize(static_cast<std::size_t>(units));
        for(GLint i=0;i<units;++i) {
            glActiveTexture(GL_TEXTURE0+i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&textures_[i][0]);
            glGetIntegerv(GL_TEXTURE_BINDING_3D,&textures_[i][1]);
            glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP,&textures_[i][2]);
        }
        glActiveTexture(active_);
    }
    ~OpenGlPreparationBindings() {
        for(std::size_t i=0;i<textures_.size();++i) {
            glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(i));
            glBindTexture(GL_TEXTURE_2D,textures_[i][0]); glBindTexture(GL_TEXTURE_3D,textures_[i][1]);
            glBindTexture(GL_TEXTURE_CUBE_MAP,textures_[i][2]);
        }
        glActiveTexture(active_); glBindVertexArray(vao_); glUseProgram(program_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw_); glBindFramebuffer(GL_READ_FRAMEBUFFER,read_);
        glBindRenderbuffer(GL_RENDERBUFFER,renderbuffer_);
        glPixelStorei(GL_UNPACK_ALIGNMENT,unpack_); glPixelStorei(GL_PACK_ALIGNMENT,pack_);
        glViewport(viewport_[0],viewport_[1],viewport_[2],viewport_[3]);
    }
    OpenGlPreparationBindings(const OpenGlPreparationBindings&) = delete;
    OpenGlPreparationBindings& operator=(const OpenGlPreparationBindings&) = delete;
private:
    GLint active_{0},vao_{0},program_{0},draw_{0},read_{0},renderbuffer_{0},unpack_{4},pack_{4};
    std::array<GLint,4> viewport_{};
    std::vector<std::array<GLint,3>> textures_;
};
