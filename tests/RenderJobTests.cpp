#include "runtime/BatchRuntime.h"
#include "runtime/RenderJob.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool hasOutputDiagnostic(const BatchFrameResult& result,
                         BatchOutputDiagnosticCode code,
                         BatchOutputRecoveryAction action) {
    for (const auto& diagnostic : result.outputDiagnostics) {
        if (diagnostic.code == code && diagnostic.action == action) return true;
    }
    return false;
}
}

int main() {
    try {
        const std::filesystem::path sourceRoot(MYRENDERER_SOURCE_DIR);
        const std::filesystem::path jobPath = sourceRoot / "assets" / "renderjobs"
            / "01_cpu_reference.renderjob";
        RenderJob job;
        std::string error;
        require(loadRenderJob(jobPath, job, error), error.c_str());
        require(job.schemaVersion == 1, "Render Job schema version was not loaded");
        require(job.outputs.size() == 8U, "Render Job AOV list was not loaded");
        require(job.outputFormats.size() == 2U, "Render Job output formats were not loaded");
        require(renderJobFrameStem(job, 7).filename() == "frame_0007", "frame token expansion failed");
        require(validateRenderJobAssets(job, error), error.c_str());

        RenderJob rasterJob;
        rasterJob = job; rasterJob.renderer = "raster"; rasterJob.resume = false;
        rasterJob.outputFormats = {pathtracer::RenderFileFormat::Png};
        rasterJob.outputs = {pathtracer::RenderOutput::Beauty};
        require(rasterJob.renderer == "raster", "coastal fixture must select the raster backend");
        require(rasterJob.rasterBackend=="opengl","Legacy raster jobs must retain OpenGL");
        RenderJob gpuJob;
        require(loadRenderJob(sourceRoot/"assets/renderjobs/21_gpu_path_traced.renderjob",gpuJob,error),error.c_str());
        require(gpuJob.renderer=="gpu-path-traced" && gpuJob.outputs.size()==8,"GPU PT fixture must select GPU and all AOVs");
        require(validateQueueRenderJob(gpuJob,error),"GPU PT must support background Render Queue submission");
        gpuJob.outputs.push_back(pathtracer::RenderOutput::DenoisedBeauty);
        require(validateQueueRenderJob(gpuJob,error),"GPU Queue must support explicit spatial output");
        auto wrongSpatialBackend=gpuJob;wrongSpatialBackend.renderer="cpu-path-traced";
        require(!validateRenderJob(wrongSpatialBackend,error) && error.find("denoised-beauty")!=std::string::npos,"CPU must reject GPU spatial output");
        gpuJob.outputs.pop_back();
        require(!gpuJob.gpuTemporalDenoise,"Legacy GPU job must remain Raw");
        gpuJob.outputs.push_back(pathtracer::RenderOutput::AccumulatedBeauty);
        require(!validateRenderJob(gpuJob,error),"Accumulated output must require explicit temporal opt-in");
        gpuJob.gpuTemporalDenoise=true;require(validateQueueRenderJob(gpuJob,error),error.c_str());
        auto wrongTemporal=gpuJob;wrongTemporal.renderer="cpu-path-traced";
        require(!validateRenderJob(wrongTemporal,error),"CPU must reject temporal GPU jobs");
        wrongTemporal=gpuJob;wrongTemporal.outputs={pathtracer::RenderOutput::Beauty};
        require(!validateRenderJob(wrongTemporal,error),"Unused temporal flag must fail rather than silently do nothing");
        gpuJob.outputs.pop_back();gpuJob.gpuTemporalDenoise=false;
        gpuJob.schemaVersion=3;require(!validateRenderJob(gpuJob,error),"Legacy schema must reject GPU PT");
        gpuJob.schemaVersion=4;gpuJob.resume=true;require(!validateRenderJob(gpuJob,error),"GPU PT C1 must reject unverified resume");
        gpuJob.resume=false;gpuJob.renderSettings.width=1280;gpuJob.renderSettings.height=720;
        require(validateQueueRenderJob(gpuJob,error),"GPU PT Queue must accept native 720p");
        gpuJob.renderSettings.width=720;gpuJob.renderSettings.height=1280;
        require(validateRenderJob(gpuJob,error),"GPU PT must accept portrait 720p");
        gpuJob.renderSettings.width=1024;gpuJob.renderSettings.height=1024;
        require(validateRenderJob(gpuJob,error),"GPU PT must retain the old maximum square extent");
        gpuJob.renderSettings.width=1281;require(!validateRenderJob(gpuJob,error),"GPU PT must bound dispatch width");
        gpuJob.renderSettings.width=1280;gpuJob.renderSettings.height=1281;
        require(!validateRenderJob(gpuJob,error),"GPU PT must bound dispatch height");
        gpuJob.renderSettings.width=0;gpuJob.renderSettings.height=720;
        require(!validateRenderJob(gpuJob,error),"GPU PT must reject zero dimensions");
        RenderJob authoredVulkan;
        require(loadRenderJob(sourceRoot/"assets/renderjobs/17_vulkan_baseline.renderjob",authoredVulkan,error),error.c_str());
        require(authoredVulkan.rasterBackend=="vulkan" && authoredVulkan.schemaVersion==4,"Authored Vulkan backend must load");
        auto vulkanJob=rasterJob;vulkanJob.schemaVersion=4;vulkanJob.rasterBackend="vulkan";
        require(validateRenderJob(vulkanJob,error),error.c_str());
        vulkanJob.schemaVersion=3;require(!validateRenderJob(vulkanJob,error),"Legacy schema must not opt into Vulkan");
        vulkanJob.schemaVersion=4;vulkanJob.rasterTemporalAccumulation=true;
        require(!validateRenderJob(vulkanJob,error),"Vulkan must reject unsupported temporal accumulation");
        vulkanJob.rasterTemporalAccumulation=false;vulkanJob.rasterBackend="unknown";
        require(!validateRenderJob(vulkanJob,error),"Unknown raster backend must fail");
        require(validateRenderJobAssets(rasterJob, error), error.c_str());
        BatchFrameResult wrongBackend;
        require(!runRenderJobFrame(rasterJob, 0, wrongBackend, error),
                "CPU Batch must reject raster frames explicitly");
        require(error.find("raster-sequence") != std::string::npos,
                "raster backend rejection must name its command");
        require(!validateQueueRenderJob(rasterJob, error)
                    && error.find("raster-sequence") != std::string::npos,
                "Queue support validation must reject Raster with an actionable diagnostic");
        RenderJob unsupportedFormat = rasterJob;
        unsupportedFormat.outputFormats = {pathtracer::RenderFileFormat::OpenExr};
        require(!validateRenderJob(unsupportedFormat, error), "Raster EXR must be rejected");
        RenderJob unsupportedCache = rasterJob;
        unsupportedCache.simulationCache = "missing-cache.json";
        require(!validateRenderJob(unsupportedCache, error), "Raster cache must be rejected");
        unsupportedCache = job;
        unsupportedCache.simulationCache = "missing-cache.json";
        require(!validateRenderJob(unsupportedCache, error), "CPU cache without explicit module must be rejected");
        rasterJob.resume = true;
        require(!validateRenderJob(rasterJob, error),
                "raster resume must be rejected until output manifests are implemented");
        rasterJob.resume = false;
        rasterJob.outputs.push_back(pathtracer::RenderOutput::Depth);
        require(!validateRenderJob(rasterJob, error),
                "raster AOVs must be rejected until supported");

        const std::filesystem::path outputRoot = std::filesystem::temp_directory_path()
            / "MyRendererRenderJobAcceptance";
        std::error_code cleanupError;
        std::filesystem::remove_all(outputRoot, cleanupError);
        std::filesystem::create_directories(outputRoot);
        {
            std::ifstream file(sourceRoot/"assets/renderjobs/21_gpu_path_traced.renderjob");
            const std::string original((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());
            const auto authored=outputRoot/"temporal.renderjob";
            const auto attempt=[&](const std::string& flag,bool success){
                auto text=original;const std::string relativeScene="../scenes/fixtures/40_gpu_path_traced.myscene";
                const auto sceneIndex=text.find(relativeScene);require(sceneIndex!=std::string::npos,"GPU fixture Scene missing");text.replace(sceneIndex,relativeScene.size(),(sourceRoot/"assets/scenes/fixtures/40_gpu_path_traced.myscene").generic_string());
                const auto index=text.find("\"beauty\"");require(index!=std::string::npos,"GPU fixture missing Beauty");text.replace(index,8,"\"accumulated-beauty\"");text.insert(text.find('{')+1,flag+",");
                {std::ofstream next(authored);next<<text;}
                RenderJob parsed=job;const bool loaded=loadRenderJob(authored,parsed,error);
                if(loaded!=success)throw std::runtime_error("Temporal authored Job validation mismatch: "+error);
                if(success)require(parsed.gpuTemporalDenoise && parsed.outputs.front()==pathtracer::RenderOutput::AccumulatedBeauty,"Temporal authored Job not applied");
                else require(parsed.renderer==job.renderer && parsed.sourcePath==job.sourcePath,"Invalid temporal Job replaced previous state");
            };
            attempt("\"gpuTemporalDenoise\":true",true);
            attempt("\"gpuTemporalDenoise\":false",false);
            attempt("\"gpuTemporalDenoise\":\"true\"",false);
            attempt("\"gpuTemporalDenoise\":true,\"gpuTemporalDenoise\":true",false);
        }
        job.renderSettings.width = 16U;
        job.renderSettings.height = 16U;
        job.renderSettings.samplesPerPixel = 1U;
        job.startFrame = 0;
        job.endFrame = 0;
        job.outputs = {pathtracer::RenderOutput::Beauty, pathtracer::RenderOutput::Normal};
        job.outputStemPattern = outputRoot / "frame_{frame:04}";
        job.resume = true;

        const std::filesystem::path exrJobPath = outputRoot / "exr.renderjob";
        const std::filesystem::path exrStem = outputRoot / "exr" / "frame_{frame:04}";
        {
            std::ofstream exrJob(exrJobPath, std::ios::binary | std::ios::trunc);
            exrJob << "{\n"
                   << "  \"format\": \"MyRendererRenderJob\",\n"
                   << "  \"schemaVersion\": 1,\n"
                   << "  \"scene\": \"" << job.scenePath.generic_u8string() << "\",\n"
                   << "  \"renderer\": \"cpu-path-traced\",\n"
                   << "  \"camera\": \"scene\",\n"
                   << "  \"resolution\": [8, 8],\n"
                   << "  \"frames\": {\"start\": 0, \"end\": 0, \"fps\": 24},\n"
                   << "  \"sampling\": {\"spp\": 1, \"maxDepth\": 2, \"seed\": 7},\n"
                   << "  \"aovs\": [\"beauty\"],\n"
                   << "  \"output\": {\"path\": \"" << exrStem.generic_u8string()
                   << "\", \"formats\": [\"exr\"], \"resume\": true},\n"
                   << "  \"simulationCache\": \"\",\n"
                   << "  \"failurePolicy\": \"stop\"\n"
                   << "}\n";
            require(static_cast<bool>(exrJob), "failed to write OpenEXR Render Job fixture");
        }
        RenderJob exrJob;
        require(loadRenderJob(exrJobPath, exrJob, error), error.c_str());
        require(exrJob.outputFormats.size() == 1U
                && exrJob.outputFormats[0] == pathtracer::RenderFileFormat::OpenExr,
                "OpenEXR output format was not parsed");
        BatchFrameResult exrResult;
        require(runRenderJobFrame(exrJob, 0, exrResult, error), error.c_str());
        const std::filesystem::path exrPath = outputRoot / "exr" / "frame_0000.exr";
        require(std::filesystem::is_regular_file(exrPath), "OpenEXR output was not produced");
        require(!std::filesystem::exists(outputRoot / "exr" / "frame_0000.png")
                && !std::filesystem::exists(outputRoot / "exr" / "frame_0000.hdr"),
                "unrequested image formats were produced");
        require(exrResult.outputs.size() == 2U,
                "OpenEXR frame should report one image and one report");
        std::array<unsigned char, 4> exrMagic{};
        {
            std::ifstream exrFile(exrPath, std::ios::binary);
            exrFile.read(reinterpret_cast<char*>(exrMagic.data()),
                         static_cast<std::streamsize>(exrMagic.size()));
            require(static_cast<bool>(exrFile), "OpenEXR output header could not be read");
        }
        require(exrMagic == std::array<unsigned char, 4>{0x76U, 0x2fU, 0x31U, 0x01U},
                "OpenEXR output magic is invalid");
        BatchFrameResult exrResumed;
        require(runRenderJobFrame(exrJob, 0, exrResumed, error), error.c_str());
        require(exrResumed.status == BatchFrameStatus::Skipped,
                "OpenEXR-only complete frame was not resumed/skipped");

        RenderJob cancelledJob = job;
        cancelledJob.outputStemPattern = outputRoot / "cancelled" / "frame_{frame:04}";
        cancelledJob.renderSettings.samplesPerPixel = 1000000U;
        CancellationToken cancellation;
        std::thread cancelThread([&cancellation] {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            cancellation.requestCancellation();
        });
        BatchFrameResult cancelled;
        const bool cancelledFrameCompleted = runRenderJobFrame(
            cancelledJob, 0, cancelled, error, &cancellation);
        cancelThread.join();
        require(!cancelledFrameCompleted, "cancelled frame unexpectedly rendered");
        require(cancelled.status == BatchFrameStatus::Cancelled,
                "cancelled frame did not expose Cancelled status");
        require(cancelled.outputs.empty(), "cancelled frame published output paths");
        require(!std::filesystem::exists(outputRoot / "cancelled"),
                "cancelled frame left output artifacts");

        BatchFrameResult first;
        require(runRenderJobFrame(job, 0, first, error), error.c_str());
        require(!first.skipped, "first frame unexpectedly skipped");
        require(first.status == BatchFrameStatus::Complete,
                "rendered frame did not expose Complete status");
        require(std::filesystem::is_regular_file(outputRoot / "frame_0000.png"),
                "beauty PNG was not produced");
        require(std::filesystem::is_regular_file(outputRoot / "frame_0000.hdr"),
                "beauty HDR was not produced");
        require(std::filesystem::is_regular_file(outputRoot / "frame_0000-normal.png"),
                "normal AOV was not produced");
        require(std::filesystem::is_regular_file(outputRoot / "frame_0000-report.json"),
                "frame report was not produced");
        {
            std::ifstream report(outputRoot / "frame_0000-report.json", std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(report)),
                                   std::istreambuf_iterator<char>());
            require(text.find("\"format\": \"MyRendererFrameReport\"") != std::string::npos
                    && text.find("\"schemaVersion\": 2") != std::string::npos
                    && text.find("\"aovs\": [\"beauty\", \"normal\"]")
                        != std::string::npos,
                    "frame report does not contain the schema 2 output manifest");
        }

        BatchFrameResult resumed;
        require(runRenderJobFrame(job, 0, resumed, error), error.c_str());
        require(resumed.skipped, "complete frame was not resumed/skipped");
        require(resumed.status == BatchFrameStatus::Skipped,
                "resumed frame did not expose Skipped status");

        std::filesystem::remove(outputRoot / "frame_0000-report.json");
        BatchFrameResult missingReportRecovered;
        require(runRenderJobFrame(job, 0, missingReportRecovered, error), error.c_str());
        require(hasOutputDiagnostic(missingReportRecovered,
                                    BatchOutputDiagnosticCode::MissingReport,
                                    BatchOutputRecoveryAction::CleanAndRerender),
                "missing report was not diagnosed and safely re-rendered");
        require(std::filesystem::is_regular_file(outputRoot / "frame_0000-report.json"),
                "missing report recovery did not recreate the report");

        std::filesystem::remove(outputRoot / "frame_0000-normal.hdr");
        BatchFrameResult interruptedCommitRecovered;
        require(runRenderJobFrame(job, 0, interruptedCommitRecovered, error), error.c_str());
        require(hasOutputDiagnostic(interruptedCommitRecovered,
                                    BatchOutputDiagnosticCode::IncompleteCommit,
                                    BatchOutputRecoveryAction::CleanAndRerender),
                "interrupted commit was not diagnosed and safely re-rendered");

        const std::filesystem::path stalePartial = outputRoot / "frame_0000.partial.png";
        {
            std::ofstream partial(stalePartial, std::ios::binary | std::ios::trunc);
            partial << "interrupted encoder";
        }
        BatchFrameResult stalePartialRecovered;
        require(runRenderJobFrame(job, 0, stalePartialRecovered, error), error.c_str());
        require(hasOutputDiagnostic(stalePartialRecovered,
                                    BatchOutputDiagnosticCode::StalePartial,
                                    BatchOutputRecoveryAction::CleanAndRerender),
                "stale partial artifact was not diagnosed and safely re-rendered");
        require(!std::filesystem::exists(stalePartial),
                "stale partial artifact survived recovery");

        RenderJob pngOnly = job;
        pngOnly.outputFormats = {pathtracer::RenderFileFormat::Png};
        BatchFrameResult formatMismatchRecovered;
        require(runRenderJobFrame(pngOnly, 0, formatMismatchRecovered, error), error.c_str());
        require(hasOutputDiagnostic(formatMismatchRecovered,
                                    BatchOutputDiagnosticCode::FormatSetMismatch,
                                    BatchOutputRecoveryAction::CleanAndRerender),
                "format-set mismatch was not diagnosed and safely re-rendered");
        require(!std::filesystem::exists(outputRoot / "frame_0000.hdr")
                && !std::filesystem::exists(outputRoot / "frame_0000-normal.hdr"),
                "format-set recovery left stale unrequested HDR outputs");

        {
            std::ofstream partial(stalePartial, std::ios::binary | std::ios::trunc);
            partial << "must be preserved";
        }
        RenderJob refuseRecovery = pngOnly;
        refuseRecovery.resume = false;
        BatchFrameResult refused;
        require(!runRenderJobFrame(refuseRecovery, 0, refused, error),
                "resume=false unexpectedly cleaned an abnormal output set");
        require(hasOutputDiagnostic(refused,
                                    BatchOutputDiagnosticCode::StalePartial,
                                    BatchOutputRecoveryAction::RefuseOverwrite),
                "resume=false did not expose the refusal diagnostic");
        require(std::filesystem::is_regular_file(stalePartial),
                "resume=false modified the abnormal output set");
        std::filesystem::remove(stalePartial);

        RenderJob sequenceJob = job;
        sequenceJob.startFrame = 0;
        sequenceJob.endFrame = 1;
        sequenceJob.outputs = {pathtracer::RenderOutput::Beauty};
        sequenceJob.outputStemPattern = outputRoot / "sequence" / "frame_{frame:04}";
        int progressEvents = 0;
        const BatchSequenceResult sequence = runRenderJobSequence(
            sequenceJob,
            nullptr,
            [&progressEvents](const BatchSequenceProgress&) { ++progressEvents; }
        );
        require(sequence.status == BatchFrameStatus::Complete,
                "shared sequence runtime did not complete");
        require(sequence.completedFrames == 2 && sequence.totalFrames == 2,
                "shared sequence runtime reported incorrect progress");
        require(sequence.outputCount == 6U,
                "shared sequence runtime reported incorrect output count");
        require(progressEvents >= 5, "shared sequence runtime did not publish progress");

        std::filesystem::remove(outputRoot / "sequence" / "frame_0000-report.json");
        const BatchSequenceResult recoveredSequence = runRenderJobSequence(sequenceJob);
        require(recoveredSequence.status == BatchFrameStatus::Complete
                && recoveredSequence.recoveredFrames == 1
                && recoveredSequence.skippedFrames == 1,
                "sequence recovery did not report one recovered and one skipped frame");
        require(!recoveredSequence.outputDiagnostics.empty()
                && recoveredSequence.outputDiagnostics.front().frame == 0,
                "sequence recovery did not propagate structured frame diagnostics");

        const std::filesystem::path originalPattern = sequenceJob.outputStemPattern;
        require(!applyRenderJobOutputOverride(
                    sequenceJob, outputRoot / "override" / "frame", error),
                "sequence output override without a frame token unexpectedly succeeded");
        require(sequenceJob.outputStemPattern == originalPattern,
                "failed output override mutated the Render Job");
        require(applyRenderJobOutputOverride(
                    sequenceJob, outputRoot / "override" / "frame_{frame:03}", error),
                error.c_str());
        require(renderJobFrameStem(sequenceJob, 7).filename() == "frame_007",
                "valid output override was not applied");

        RenderJob unchanged = job;
        const std::filesystem::path invalidPath = outputRoot / "invalid.renderjob";
        {
            std::ofstream invalid(invalidPath);
            invalid << "{not json";
        }
        require(!loadRenderJob(invalidPath, unchanged, error), "invalid JSON unexpectedly loaded");
        require(unchanged.scenePath == job.scenePath, "failed load mutated the destination job");

        auto retiredModuleJob = job;
        retiredModuleJob.module.id = "myrenderer.core.turntable";
        require(!validateRenderJobAssets(retiredModuleJob, error)
            && error.find("removed") != std::string::npos, "Retired module execution was accepted");
        const auto retiredScenePath = outputRoot / "retired-playback.myscene";
        { std::ofstream scene(retiredScenePath); scene << R"({"format":"MyRendererScene","version":2,"playback":{"prismEnabled":true},"entities":[]})"; }
        auto retiredPlaybackJob = job;
        retiredPlaybackJob.scenePath = retiredScenePath;
        retiredPlaybackJob.outputStemPattern = (outputRoot / "retired-frame_{frame:04}").generic_string();
        const auto partial = renderJobFramePath(retiredPlaybackJob, 0, ".png.partial.png");
        { std::ofstream existing(partial); existing << "preserve partial output"; }
        BatchFrameResult rejected;
        require(!runRenderJobFrame(retiredPlaybackJob, 0, rejected, error)
            && error.find("removed") != std::string::npos, "Retired spectral playback executed");
        std::ifstream existing(partial);
        require(std::string(std::istreambuf_iterator<char>(existing), {}) == "preserve partial output",
            "Rejected legacy input cleaned an existing partial output");
        std::filesystem::remove_all(outputRoot, cleanupError);
        std::cout << "Render Job schema, output recovery diagnostics, cancellation, atomic output, and resume tests passed\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "Render Job tests failed: " << exception.what() << '\n';
        return 1;
    }
}
