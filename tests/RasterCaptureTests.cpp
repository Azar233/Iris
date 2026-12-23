#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "runtime/RenderJob.h"
#include "runtime/RasterFrameReport.h"
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::string read(const std::filesystem::path& path){std::ifstream f(path);return std::string(std::istreambuf_iterator<char>(f),{});}
void writeJob(const std::filesystem::path& path,const std::filesystem::path& scene,int schema,
    const std::string& capture,const std::string& renderer="raster"){
    std::ofstream f(path);
    f << "{\"format\":\"MyRendererRenderJob\",\"schemaVersion\":" << schema
      << ",\"scene\":\"" << scene.generic_string() << "\",\"renderer\":\"" << renderer
      << "\",\"resolution\":[32,32],\"frames\":{\"start\":0,\"end\":0,\"fps\":24},"
      << "\"sampling\":{\"spp\":1,\"maxDepth\":1,\"seed\":42},\"aovs\":[\"beauty\"],"
      << "\"output\":{\"path\":\"frame\",\"formats\":[\"png\"]}" << capture << '}';
}
}
int main(){try{
    const auto root=std::filesystem::current_path()/"raster-capture-test";
    std::filesystem::create_directories(root);
    const auto path=root/"job.renderjob";
    const auto scene=std::filesystem::path(MYRENDERER_SOURCE_DIR)/"assets/scenes/fixtures/10_reference_pathtracer_pbr_hdri.myscene";
    std::string error;RenderJob job;
    const std::string raster=",\"raster\":{\"determinism\":true,\"warmupFrames\":0,\"temporalAccumulation\":false}";
    const std::string sequence=",\"shaderScene\":{\"version\":1,\"history\":\"reset-at-start\",\"warmupFrames\":3}";
    writeJob(path,scene,3,raster);
    require(loadRenderJob(path,job,error),error.c_str());
    const auto previousScene = job.scenePath;
    writeJob(path,scene,4,raster+sequence);
    require(!loadRenderJob(path,job,error) && job.scenePath == previousScene
        && error.find("removed") != std::string::npos, "Retired sequence accepted or changed current Job");
    for(const auto& invalid:{std::string(",\"shaderScene\":{\"version\":2,\"history\":\"reset-at-start\",\"warmupFrames\":3}"),
        std::string(",\"shaderScene\":{\"version\":1,\"history\":\"keep\",\"warmupFrames\":3}"),
        std::string(",\"shaderScene\":{\"version\":1,\"history\":\"reset-at-start\",\"warmupFrames\":3,\"warmupFrames\":4}"),
        std::string(",\"shaderScene\":{\"version\":1,\"history\":\"reset-at-start\",\"warmupFrames\":3,\"extra\":0}")}) {
        writeJob(path,scene,4,raster+invalid);
        require(!loadRenderJob(path,job,error)&&job.shaderSceneWarmupFrames==0,"Invalid sequence mutated loaded Job");
    }
    writeJob(path,scene,3,raster+sequence);
    require(!loadRenderJob(path,job,error),"Legacy schema must reject sequence opt-in");
    writeJob(path,scene,3,",\"raster\":{\"determinism\":false,\"warmupFrames\":7,\"temporalAccumulation\":true}");
    require(loadRenderJob(path,job,error),error.c_str());
    require(!job.rasterDeterminism&&job.rasterWarmupFrames==7&&job.rasterTemporalAccumulation,"capture fields must load");
    for(const auto& invalid:{std::string(""),std::string(",\"raster\":{\"determinism\":true,\"warmupFrames\":2,\"temporalAccumulation\":true}"),
        std::string(",\"raster\":{\"determinism\":false,\"warmupFrames\":241,\"temporalAccumulation\":false}"),
        std::string(",\"raster\":{\"determinism\":0,\"warmupFrames\":0,\"temporalAccumulation\":false}"),
        std::string(",\"raster\":{\"determinism\":true,\"warmupFrames\":-1,\"temporalAccumulation\":false}"),
        std::string(",\"raster\":{\"determinism\":true,\"warmupFrames\":1.5,\"temporalAccumulation\":false}"),
        std::string(",\"raster\":{\"determinism\":true,\"warmupFrames\":0}")}){
        writeJob(path,scene,3,invalid);
        require(!loadRenderJob(path,job,error),"invalid capture schema must fail");
        require(job.rasterWarmupFrames==7&&job.rasterTemporalAccumulation,"failed loads must preserve the previous job");
    }
    writeJob(path,scene,2,",\"raster\":{\"determinism\":true,\"warmupFrames\":0,\"temporalAccumulation\":false}");
    require(!loadRenderJob(path,job,error),"older schema cannot silently carry new controls");
    writeJob(path,scene,3,",\"raster\":{\"determinism\":true,\"warmupFrames\":0,\"temporalAccumulation\":false}","cpu-path-traced");
    require(!loadRenderJob(path,job,error),"CPU jobs cannot carry raster controls");
    writeJob(path,scene,2,"");require(loadRenderJob(path,job,error),error.c_str());
    require(job.rasterDeterminism&&job.rasterWarmupFrames==0&&!job.rasterTemporalAccumulation,"legacy raster defaults must be history-free");
    RendererSettings settings; settings.temporalAaEnabled = true;
    require(writeRasterFrameReport(root/"first.json",job,0,settings,"test GPU",error),error.c_str());
    require(writeRasterFrameReport(root/"second.json",job,0,settings,"test GPU",error),error.c_str());
    const auto report=read(root/"first.json");
    require(report==read(root/"second.json"),"unchanged metadata must repeat exactly");
    require(report.find("\"effectiveTaa\": false")!=std::string::npos
        ,"determinism must override requested history in metadata");
    require(report.find("\"buildId\": \"\"")==std::string::npos
        && report.find("\"buildId\"")!=std::string::npos && report.find("\"timeStepSeconds\"")!=std::string::npos
       ,"Native report lost build/API/time-step identity");
    {
        const auto dependency=root/"model-buffer.bin";
        {std::ofstream f(dependency);f<<"mesh";}
        capture::InputManifest manifest;manifest.record(dependency);
        require(writeRasterFrameReport(root/"validated.json",job,0,settings,"test GPU",error,&manifest),error.c_str());
        require(read(root/"validated.json").find("\"complete\": false")!=std::string::npos,"Partial helper manifest must not claim binary coverage");
        {std::ofstream f(dependency);f<<"edit";}
        require(!writeRasterFrameReport(root/"rejected.json",job,0,settings,"test GPU",error,&manifest),"Changed input report must fail");
        require(!std::filesystem::exists(root/"rejected.json"),"Invalid input must not publish a report");
    }
    require(!writeRasterFrameReport(root/"absent"/"report.json",job,0,settings,"test GPU",error),"report write failure must propagate");
    {
        auto vulkanJob=job;vulkanJob.schemaVersion=4;vulkanJob.rasterBackend="vulkan";vulkanJob.rasterDeterminism=false;
        RendererSettings effective;effective.vulkanRaster=true;effective.temporalAaEnabled=true;
        iris::vulkan::RasterStatistics statistics;statistics.device="metadata unit test";statistics.deviceLocalBytes=4096;
        require(!writeRasterFrameReport(root/"missing-vulkan.json",vulkanJob,0,effective,"test GPU",error),"Vulkan report must require actual statistics");
        require(!std::filesystem::exists(root/"missing-vulkan.json"),"Missing Vulkan statistics published a report");
        require(writeRasterFrameReport(root/"vulkan.json",vulkanJob,0,effective,"test GPU",error,nullptr,nullptr,&statistics),error.c_str());
        const auto metadata=read(root/"vulkan.json");
        require(metadata.find("\"effectiveTaa\": false")!=std::string::npos && metadata.find("\"deviceLocalBytes\": 4096")!=std::string::npos,
            "Vulkan report must record effective history and memory instead of requested OpenGL settings");
    }

    std::cout<<"Raster capture schema and metadata: PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
