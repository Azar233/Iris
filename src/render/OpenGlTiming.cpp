#include "render/Renderer.h"
#include <glad/gl.h>
#include <algorithm>
#include <chrono>

std::size_t Renderer::beginGpuTiming() {
    for (std::size_t index = 0; index < timingQueries_.size(); ++index) {
        if (!timingQueryPending_[index]) {
            continue;
        }
        GLint available = GL_FALSE;
        glGetQueryObjectiv(timingQueries_[index], GL_QUERY_RESULT_AVAILABLE, &available);
        if (available == GL_TRUE) {
            GLuint64 elapsedNanoseconds = 0U;
            glGetQueryObjectui64v(timingQueries_[index], GL_QUERY_RESULT, &elapsedNanoseconds);
            const double measured = static_cast<double>(elapsedNanoseconds) / 1'000'000.0;
            latestGpuFrameMeasurementMilliseconds_ = measured;
            gpuFrameTimeMilliseconds_ =
                hasGpuFrameTime_ ? gpuFrameTimeMilliseconds_ * 0.9 + measured * 0.1 : measured;
            hasGpuFrameTime_ = true;
            ++gpuFrameMeasurementSerial_;
            timingQueryPending_[index] = false;
        }
    }

    for (std::size_t index = 0; index < passTimingPending_.size(); ++index) {
        if (!passTimingPending_[index]) continue;
        GLint startAvailable = GL_FALSE;
        GLint endAvailable = GL_FALSE;
        glGetQueryObjectiv(passStartQueries_[index], GL_QUERY_RESULT_AVAILABLE, &startAvailable);
        glGetQueryObjectiv(passEndQueries_[index], GL_QUERY_RESULT_AVAILABLE, &endAvailable);
        if (startAvailable != GL_TRUE || endAvailable != GL_TRUE) continue;
        GLuint64 startTimestamp = 0U;
        GLuint64 endTimestamp = 0U;
        glGetQueryObjectui64v(passStartQueries_[index], GL_QUERY_RESULT, &startTimestamp);
        glGetQueryObjectui64v(passEndQueries_[index], GL_QUERY_RESULT, &endTimestamp);
        const double measured =
            endTimestamp >= startTimestamp ? static_cast<double>(endTimestamp - startTimestamp) / 1'000'000.0 : 0.0;
        const std::string& name = passTimingNames_[index];
        auto timing = std::find_if(gpuPassTimings_.begin(), gpuPassTimings_.end(),
                                   [&](const GpuPassTiming& candidate) { return candidate.name == name; });
        if (timing == gpuPassTimings_.end()) {
            gpuPassTimings_.push_back(GpuPassTiming{name, measured, measured, 1U});
        } else {
            timing->latestMilliseconds = measured;
            timing->milliseconds =
                timing->measurementSerial > 0U ? timing->milliseconds * 0.9 + measured * 0.1 : measured;
            ++timing->measurementSerial;
        }
        passTimingPending_[index] = false;
    }

    std::size_t timingQuery = timingQueries_.size();
    for (std::size_t offset = 0; offset < timingQueries_.size(); ++offset) {
        const std::size_t candidate = (nextTimingQuery_ + offset) % timingQueries_.size();
        if (!timingQueryPending_[candidate]) {
            timingQuery = candidate;
            glBeginQuery(GL_TIME_ELAPSED, timingQueries_[candidate]);
            break;
        }
    }
    return timingQuery;
}
void Renderer::executePasses(const RenderPassSequence& sequence, std::size_t timingQuery) {
    activePassNames_ = sequence.names();
    activePassContexts_ = sequence.contexts();
    std::chrono::steady_clock::time_point cpuPassStart;
    std::array<std::size_t, maxProfiledPasses_> activePassQuerySlots{};
    activePassQuerySlots.fill(passTimingPending_.size());
    const bool hasDebugGroups = GLAD_GL_KHR_debug != 0 && glPushDebugGroup != nullptr && glPopDebugGroup != nullptr;
    sequence.run(
        [&](std::size_t passIndex, const RenderPassContext& context) {
            cpuPassStart = std::chrono::steady_clock::now();
            stateCache_.invalidate();
            stateCache_.apply(context.state);
            if (context.viewportWidth > 0 && context.viewportHeight > 0) {
                glViewport(0, 0, context.viewportWidth, context.viewportHeight);
            }
            if (context.clearMask != 0U) glClear(context.clearMask);
            if (hasDebugGroups) {
                glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, static_cast<GLuint>(passIndex + 1U), -1,
                                 context.name.c_str());
            }
            if (passIndex >= maxProfiledPasses_) return;
            const std::size_t ring = nextPassTimingRing_[passIndex];
            const std::size_t slot = passIndex * passTimingRingSize_ + ring;
            if (passTimingPending_[slot]) return;
            glQueryCounter(passStartQueries_[slot], GL_TIMESTAMP);
            activePassQuerySlots[passIndex] = slot;
        },
        [&](std::size_t passIndex, const RenderPassContext& context) {
            cpuPassTimings_.emplace_back(
                context.name,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuPassStart).count());
            if (passIndex < maxProfiledPasses_) {
                const std::size_t slot = activePassQuerySlots[passIndex];
                if (slot < passTimingPending_.size()) {
                    glQueryCounter(passEndQueries_[slot], GL_TIMESTAMP);
                    passTimingPending_[slot] = true;
                    passTimingNames_[slot] = context.name;
                    nextPassTimingRing_[passIndex] = (nextPassTimingRing_[passIndex] + 1U) % passTimingRingSize_;
                }
            }
            if (hasDebugGroups) glPopDebugGroup();
        });
    stateCache_.invalidate();
    stateCache_.apply(RenderState{});
    if (timingQuery < timingQueries_.size()) {
        glEndQuery(GL_TIME_ELAPSED);
        timingQueryPending_[timingQuery] = true;
        nextTimingQuery_ = (timingQuery + 1U) % timingQueries_.size();
    }
}
