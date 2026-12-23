#pragma once
#include <cstddef>
#include <filesystem>
#include <memory>
#include "render/PostProcessSettings.h"

class RenderTarget;
class Shader;

class PostProcessor final {
public:
    explicit PostProcessor(const std::filesystem::path& shaderDirectory);
    ~PostProcessor();

    // Build a complete candidate on the context thread; publication belongs to the caller.
    static std::unique_ptr<PostProcessor> prepare(const std::filesystem::path& directory, int width, int height);

    PostProcessor(const PostProcessor&) = delete;
    PostProcessor& operator=(const PostProcessor&) = delete;

    void process(RenderTarget& target, const PostProcessSettings& settings, unsigned int hdrTexture = 0U);
    void prepareResources(int width, int height);
    void invalidateHistory() { historyValid_ = false; }
    std::size_t drawCallCount() const { return lastDrawCalls_; }
    std::size_t estimatedBytes() const;

private:
    void releaseResources();
    std::size_t lastDrawCalls_{0};
    void resize(int width, int height);
    void drawFullscreen() const;

    std::unique_ptr<Shader> extractShader_;
    std::unique_ptr<Shader> blurShader_;
    std::unique_ptr<Shader> compositeShader_;
    std::unique_ptr<Shader> temporalShader_;
    unsigned int vertexArray_{0};
    unsigned int framebuffers_[2]{};
    unsigned int textures_[2]{};
    unsigned int temporalFramebuffers_[2]{};
    unsigned int historyColorTextures_[2]{};
    unsigned int historyDepthTextures_[2]{};
    unsigned int motionTextures_[2]{};
    int width_{0};
    int height_{0};
    int historyIndex_{0};
    bool historyValid_{false};
};
