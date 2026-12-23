#include "render/PostProcessor.h"
#include "render/RenderTarget.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <glad/gl.h>
#include <GLFW/glfw3.h>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class Function> void rejects(Function run) {
    bool rejected = false;
    try { run(); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Invalid postprocess input accepted");
}
void initialize(RenderTarget& target, int width, int height) {
    target.resize(width, height, 1);
    target.bindOpaqueScene();
    glClearColor(.7f, .2f, .1f, 1);
    glClearDepth(.5);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    target.resolveOpaqueScene();
    target.bindHdrSceneForOverlay();
    glClearColor(2, .2f, .1f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}
std::vector<unsigned char> pixels(RenderTarget& target) {
    target.bindFinal();
    std::vector<unsigned char> result(static_cast<std::size_t>(target.width() * target.height() * 4));
    glReadPixels(0, 0, target.width(), target.height(), GL_RGBA, GL_UNSIGNED_BYTE, result.data());
    return result;
}
void exercise() {
    const auto shaders = std::filesystem::path(MYRENDERER_SOURCE_DIR) / "shaders";
    auto processor = std::make_unique<PostProcessor>(shaders);
    RenderTarget target;
    initialize(target, 320, 180);
    PostProcessSettings settings;
    settings.bloom = false;
    settings.depthTexture = target.sceneDepthTexture();
    const auto render = [&] { processor->process(target, settings); };
    render();
    const auto reference = pixels(target);
    require(std::any_of(reference.begin(), reference.end(), [](auto value) { return value > 0 && value < 255; }),
        "Postprocess produced no color");
    settings.exposure = .25f;
    render();
    require(pixels(target) != reference, "Exposure has no effect");
    settings.exposure = 1;
    settings.bloom = true;
    render();
    require(pixels(target) != reference, "Bloom has no effect");
    require(processor->drawCallCount() == 10, "Bloom draw count mismatch");
    settings.bloom = false;
    settings.temporalAa = true;
    for (int frame = 0; frame < 64; ++frame) render();
    const auto temporal = pixels(target);
    processor->invalidateHistory();
    for (int frame = 0; frame < 64; ++frame) render();
    require(pixels(target) == temporal, "History restart changed fixed input");
    initialize(target, 160, 90);
    settings.depthTexture = target.sceneDepthTexture();
    render();
    initialize(target, 320, 180);
    settings.depthTexture = target.sceneDepthTexture();
    for (int frame = 0; frame < 64; ++frame) render();
    require(pixels(target) == temporal, "Resize restoration changed output");
    auto invalid = settings;
    invalid.depthTexture = 0;
    rejects([&] { processor->process(target, invalid); });
    rejects([&] { processor->process(target, settings, target.colorTexture()); });
    rejects([&] { processor->prepareResources(0, 90); });
    require(pixels(target) == temporal, "Rejected input changed old image");
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, target.hdrColorTexture());
    const auto bindings = [] {
        std::array<GLint, 4> state{};
        glGetIntegerv(GL_ACTIVE_TEXTURE, &state[0]);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &state[1]);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &state[2]);
        glGetIntegerv(GL_CURRENT_PROGRAM, &state[3]);
        return state;
    };
    const auto priorBindings = bindings();
    auto candidate = PostProcessor::prepare(shaders, 320, 180);
    require(bindings() == priorBindings, "Candidate preparation leaked GL bindings");
    bool failed = false;
    try { auto rejected = PostProcessor::prepare(shaders / "missing", 320, 180); }
    catch (const std::runtime_error&) { failed = true; }
    require(failed && bindings() == priorBindings, "Failed preparation did not restore bindings");
    require(pixels(target) == temporal, "Failed preparation changed old output");
    processor.swap(candidate);
    for (int frame = 0; frame < 64; ++frame) render();
    require(pixels(target) == temporal, "Recreated processor changed fixed input");
    require(processor->estimatedBytes() > 0, "Postprocess memory report missing");
    require(glGetError() == GL_NO_ERROR, "Postprocess GL error");
}
} // namespace

int main() {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    auto* window = glfwCreateWindow(64, 64, "Core postprocess contract", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    if (!gladLoadGL(glfwGetProcAddress)) { glfwDestroyWindow(window); glfwTerminate(); return 1; }
    int result = 0;
    try { exercise(); std::cout << "Core postprocess exposure/bloom/TAA/rejection/resize/rebuild: PASS\n"; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; result = 1; }
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
