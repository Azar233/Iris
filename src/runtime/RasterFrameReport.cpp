#include "IrisBuildIdentity.h"
#include "runtime/RasterFrameReport.h"
#include <fstream>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#define RAPIDJSON_NAMESPACE myrenderer_raster_report_json
#include <rapidjson/stringbuffer.h>
#include <rapidjson/prettywriter.h>
#undef RAPIDJSON_NAMESPACE
#undef RAPIDJSON_NAMESPACE_BEGIN
#undef RAPIDJSON_NAMESPACE_END
namespace json = myrenderer_raster_report_json;
namespace {
std::string fileFingerprint(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    if(!file) throw std::runtime_error("Cannot fingerprint: " + path.string());
    // FNV-1a is a content fingerprint, not a security or cross-driver pixel guarantee.
    std::uint64_t hash=14695981039346656037ULL;
    char data[4096];
    while(file){file.read(data,sizeof(data));for(std::streamsize i=0;i<file.gcount();++i){
        hash^=static_cast<unsigned char>(data[i]);hash*=1099511628211ULL;
    }}
    if(!file.eof()) throw std::runtime_error("Cannot read fingerprint input: " + path.string());
    std::ostringstream out;out<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return out.str();
}
}
bool writeRasterFrameReport(const std::filesystem::path& path,const RenderJob& job,
    int frame,const RendererSettings& settings,const std::string& gpu,std::string& error,const capture::InputManifest* manifest,
    const SceneDocument* /*scene*/,
    const iris::vulkan::RasterStatistics* vulkan) {
    try {
        if(manifest) manifest->validate();
        json::StringBuffer buffer;json::PrettyWriter<json::StringBuffer> w(buffer);
        w.StartObject();
        w.Key("format");w.String("MyRendererRasterFrameReport");
        w.Key("schemaVersion");w.Int(1);
        w.Key("jobSchemaVersion");w.Int(job.schemaVersion);
        w.Key("backend");w.String(job.rasterBackend.c_str());
        if(job.rasterBackend=="vulkan") {
            if(!vulkan)throw std::runtime_error("Vulkan frame report requires actual GPU statistics");
            w.Key("vulkan");w.StartObject();
            w.Key("device");w.String(vulkan->device.c_str());
            w.Key("cpuMilliseconds");w.Double(vulkan->cpuMilliseconds);
            w.Key("gpuMilliseconds");w.Double(vulkan->gpuMilliseconds);
            w.Key("allocatedBytes");w.Uint64(vulkan->allocatedBytes);
            w.Key("deviceLocalBytes");w.Uint64(vulkan->deviceLocalBytes);
            w.Key("swapchainPayloadEstimateBytes");w.Uint64(vulkan->swapchainPayloadEstimateBytes);
            w.Key("triangles");w.Uint(vulkan->triangles);w.Key("draws");w.Uint(vulkan->draws);
            w.Key("validationEnabled");w.Bool(vulkan->validationEnabled);
            w.Key("synchronizationValidation");w.Bool(vulkan->synchronizationValidation);
            w.Key("validationWarnings");w.Uint(vulkan->validationWarnings);w.Key("validationErrors");w.Uint(vulkan->validationErrors);
            w.Key("presentation");w.String("synchronous-readback-to-host-texture");
            w.Key("shadows");w.Bool(vulkan->rayQueryShadows);w.Key("temporalAccumulation");w.Bool(false);
            w.Key("rayQueryAvailable");w.Bool(vulkan->rayQueryAvailable);w.Key("shadowDebug");w.Bool(vulkan->shadowDebug);
            w.Key("shadowMethod");w.String(vulkan->rayQueryShadows?"ray-query-directional-hard":"none");
            w.Key("blasCount");w.Uint(vulkan->blasCount);w.Key("instanceCount");w.Uint(vulkan->instanceCount);
            w.Key("blasBuilds");w.Uint(vulkan->blasBuilds);w.Key("tlasBuilds");w.Uint(vulkan->tlasBuilds);w.Key("tlasUpdates");w.Uint(vulkan->tlasUpdates);
            w.Key("accelerationBytes");w.Uint64(vulkan->accelerationBytes);
            w.Key("accelerationCpuMilliseconds");w.Double(vulkan->accelerationCpuMilliseconds);
            w.Key("accelerationGpuMilliseconds");w.Double(vulkan->accelerationGpuMilliseconds);w.EndObject();
        }
        w.Key("frame");w.Int(frame);
        w.Key("timeSeconds");w.Double(static_cast<double>(frame-job.startFrame)/job.framesPerSecond);
        w.Key("fps");w.Int(job.framesPerSecond);
        w.Key("timeStepSeconds");w.Double(1.0/job.framesPerSecond);
        w.Key("buildId");w.String(MYRENDERER_BUILD_ID);

        w.Key("resolution");w.StartArray();w.Uint(job.renderSettings.width);w.Uint(job.renderSettings.height);w.EndArray();
        w.Key("gpu");w.String(gpu.c_str());
        w.Key("sceneFingerprint");w.String(fileFingerprint(job.scenePath).c_str());
        w.Key("jobFingerprint");w.String(job.sourcePath.empty()?"":fileFingerprint(job.sourcePath).c_str()); // Authored job content.
        w.Key("fingerprintAlgorithm");w.String("fnv1a64");
        w.Key("inputManifest");w.StartObject();
        w.Key("version");w.Int(1);w.Key("complete");w.Bool(manifest && manifest->runtimeBinariesCaptured);
        w.Key("policy");w.String("capture-before-consumption-validate-before-publication");
        w.Key("fingerprintAlgorithm");w.String("fnv1a64");
        w.Key("files");w.StartArray();
        if(manifest)for(const auto& pair:manifest->files){const auto& input=pair.second;
            w.StartObject();w.Key("path");w.String(input.path.generic_u8string().c_str());
            w.Key("exists");w.Bool(input.exists);w.Key("bytes");w.Uint64(input.bytes);
            w.Key("fingerprint");w.String(input.fingerprint.c_str());w.EndObject();}
        w.EndArray();w.EndObject();
        w.Key("module");w.String(job.module.id.c_str());
        w.Key("moduleSeed");w.Uint(job.module.seed);
        w.Key("samplingSeed");w.Uint(job.renderSettings.seed);
        w.Key("capture");w.StartObject();
        w.Key("determinism");w.Bool(job.rasterDeterminism);
        w.Key("warmupFrames");w.Int(job.rasterWarmupFrames);
        w.Key("renderedFramesAtFixedTime");w.Int(job.rasterWarmupFrames+1);
        w.Key("temporalAccumulation");w.Bool(job.rasterTemporalAccumulation);
        w.Key("historyResetPerOutput");w.Bool(true);
        w.Key("effectiveTaa");w.Bool(!settings.vulkanRaster && (settings.enscapeCubeShaderEnabled || (!job.rasterDeterminism && settings.temporalAaEnabled)));
        w.EndObject();
        w.EndObject();
        std::ofstream file(path,std::ios::binary);file.write(buffer.GetString(),static_cast<std::streamsize>(buffer.GetSize()));
        file.flush();if(!file) throw std::runtime_error("Cannot write raster frame report: " + path.string());
        error.clear();return true;
    } catch(const std::exception& e){error=e.what();return false;}
}
