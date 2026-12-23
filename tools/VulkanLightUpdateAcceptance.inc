int lightPollAcceptance(const std::filesystem::path& root,const std::filesystem::path& out) {
    using iris::vulkan::VulkanPathTracer;
    const auto same=[](const auto& a,const auto& b){return a.sum==b.sum && a.albedoSum==b.albedoSum && a.normalSum==b.normalSum && a.depthSum==b.depthSum && a.primaryHitCount==b.primaryHitCount && a.directSum==b.directSum && a.indirectSum==b.indirectSum && a.luminanceSum==b.luminanceSum && a.luminanceSquaredSum==b.luminanceSquaredSum && a.sampleCounts==b.sampleCounts;};
    auto plane=std::make_shared<ModelData>(makeGroundPlaneData());
    pathtracer::SnapshotCamera c;c.position={0,4,4};c.view=glm::lookAt(c.position,glm::vec3(0),glm::vec3(0,1,0));c.aspectRatio=320.f/180;
    const auto snapshot=[&](int event){pathtracer::SceneSnapshotLighting l;l.environment.backgroundColor=glm::vec3(.2f);l.directional.direction=glm::normalize(glm::vec3(.8f*std::sin(event*.1f),-1,.5f));l.directional.radiance=glm::vec3(1+event*.01f);pathtracer::SceneSnapshotBuilder b(c,l);b.addModel(plane,1,"poll plane",glm::mat4(1));return b.finish();};
    pathtracer::RenderSettings settings;settings.width=320;settings.height=180;settings.samplesPerPixel=4;settings.maxDepth=4;settings.seed=20261026;
    for(int lifetime=0;lifetime<2;++lifetime){
        VulkanPathTracer pt(root/"shaders/vulkan",snapshot(0),settings,true);pt.setTemporalDenoise(true);pt.setSpatialDenoise(true);while(pt.completedSamples()<4)pt.renderPreview(1,true,true);
        const auto bytes=pt.statistics().allocatedBytes;std::uint64_t previous=pt.statistics().previewGeneration;unsigned applied=0,deferred=0;
        for(int event=1;event<=120;++event){
            if(pt.pollForRestart()){require(pt.restart(snapshot(event),settings),"Polling rebuilt light backend");applied=event;}
            else ++deferred;
            pt.renderPreview(1,true,false);
            const auto& s=pt.statistics();require(s.previewGeneration>=previous && s.previewGeneration<=s.inputGeneration,"Polling preview generation regressed");previous=s.previewGeneration;
            require(s.allocatedBytes==bytes && !s.blasBuilds && !s.tlasBuilds && !s.tlasUpdates,"Polling changed GPU resources");
            if(event==40){std::atomic<bool> cancel{true};require(!pt.renderPass(&cancel,false),"Polling cancel advanced Raw");}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        for(unsigned poll=0;!pt.pollForRestart();++poll){require(poll<10000,"Polling retirement stalled");std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(applied!=120)require(pt.restart(snapshot(120),settings),"Latest input lost");
        while(pt.completedSamples()<4)pt.renderPreview(1,true,true);
        require(pt.statistics().rawReadbackBytes==0 && pt.statistics().guideReadbackBytes==0,"Polling read complete Raw/Guide");
        VulkanPathTracer fresh(root/"shaders/vulkan",snapshot(120),settings,true);fresh.setTemporalDenoise(true);fresh.setSpatialDenoise(true);while(fresh.completedSamples()<4)fresh.renderPreview(1,true,true);
        require(same(pt.image(),fresh.image()) && same(pt.accumulatedImage(),fresh.accumulatedImage()) && same(pt.spatialImage(),fresh.spatialImage()),"Coalesced final input differs from cold render");
        pathtracer::writeRenderOutput(pt.image(),pathtracer::RenderOutput::Beauty,out/("poll-"+std::to_string(lifetime)),{pathtracer::RenderFileFormat::OpenExr});
        require(!pt.statistics().validationErrors && !pt.statistics().validationWarnings && !fresh.statistics().validationErrors && !fresh.statistics().validationWarnings,"Polling Strict diagnostics");
        std::cout<<"Light poll lifetime="<<lifetime<<" deferred="<<deferred<<" latest/fresh/cancel/history/monotonic PASS\n";
    }
    return 0;
}
// Direction-only edits must preserve resources and match a cold render exactly.
int lightUpdateAcceptance(const std::filesystem::path& root,const std::filesystem::path& out,bool baseline) {
    using iris::vulkan::VulkanPathTracer;
    const auto rawEqual=[](const auto& a,const auto& b){return a.sum==b.sum && a.albedoSum==b.albedoSum && a.normalSum==b.normalSum && a.depthSum==b.depthSum && a.primaryHitCount==b.primaryHitCount && a.directSum==b.directSum && a.indirectSum==b.indirectSum && a.luminanceSum==b.luminanceSum && a.luminanceSquaredSum==b.luminanceSquaredSum && a.sampleCounts==b.sampleCounts;};
    const bool timing=std::getenv("IRIS_LIGHT_TIMING")!=nullptr;
    const auto scenePath=std::getenv("IRIS_LIGHT_SCENE")?std::filesystem::path(std::getenv("IRIS_LIGHT_SCENE")):root/"assets/benchmarks/m3c/stanford-glass.myscene";
    SceneDocument doc;std::string message;require(loadSceneDocument(scenePath,doc,message),message.c_str());
    std::vector<std::shared_ptr<ModelData>> models;AssimpImporter importer;
    for(const auto& e:doc.entities){
        require(e.parent==invalidSceneEntityId,"Light fixture needs flat hierarchy");
        models.push_back(e.modelResource=="builtin:ground-plane"?std::make_shared<ModelData>(makeGroundPlaneData()):std::make_shared<ModelData>(importer.load(scenePath.parent_path()/e.modelResource).model));
    }
    pathtracer::RenderSettings settings;settings.width=timing?1280:320;settings.height=timing?720:180;settings.samplesPerPixel=timing?1:4;settings.maxDepth=timing?4:8;settings.seed=20261026;
    Camera camera;camera.setOrbitState(doc.camera);
    pathtracer::SnapshotCamera c;c.position=camera.position();c.view=camera.viewMatrix();c.aspectRatio=float(settings.width)/settings.height;c.projection=camera.projectionMatrix(c.aspectRatio);c.verticalFieldOfViewRadians=glm::radians(camera.fieldOfView());
    auto renderer=doc.renderer;renderer.localLights=resolveSceneLocalLights(doc);
    const auto initial=pathtracer::captureSceneLighting(renderer,c.position.y);
    const auto snapshot=[&](int edit,bool environmentEdit=false,bool invalidLight=false){
        auto light=initial;
        if(edit){light.directional.direction=glm::normalize(glm::vec3((edit%2)?-.7f:.6f,-1.f,.15f+float(edit%3)*.2f));light.directional.radiance=glm::vec3(edit%2?1.7f:.4f);}
        if(!timing && edit==5)light.directional.radiance={1.7f,.5f,.2f};
        if(!timing && edit==6)light.directional.radiance=glm::vec3(0);
        if(invalidLight)light.directional.radiance.x=std::numeric_limits<float>::quiet_NaN();
        if(environmentEdit)light.environment.intensity+=.1f;
        pathtracer::SceneSnapshotBuilder b(c,light);
        for(std::size_t i=0;i<models.size();++i){const auto& e=doc.entities[i];b.addModel(models[i],e.id,e.name,e.transform.matrix(),e.tint,e.castsShadow);}
        return b.finish();
    };
    auto pt=std::make_unique<VulkanPathTracer>(root/"shaders/vulkan",snapshot(0),settings,!timing);
    if(!timing){pt->setTemporalDenoise(true);pt->setSpatialDenoise(true);}
    const auto converge=[&](){while(pt->completedSamples()<settings.samplesPerPixel)pt->renderPreview(1,true,true);};converge();
    if(std::getenv("IRIS_LIGHT_COLD_DIAGNOSTIC")){
        const auto fixed=snapshot(3);pathtracer::RenderImage previous;
        for(int lifetime=0;lifetime<12;++lifetime){
            VulkanPathTracer cold(root/"shaders/vulkan",fixed,settings,true);cold.setTemporalDenoise(true);cold.setSpatialDenoise(true);while(cold.completedSamples()<settings.samplesPerPixel)cold.renderPreview(1,true,true);
            auto image=cold.image();if(lifetime)std::cout<<"Cold/cold lifetime="<<lifetime<<" exact="<<rawEqual(previous,image)<<" beautyRMS="<<error(previous,image)<<'\n';
            pathtracer::writeRenderOutput(image,pathtracer::RenderOutput::Beauty,out/("cold-"+std::to_string(lifetime)),{pathtracer::RenderFileFormat::OpenExr});previous=std::move(image);
        }
        return 0;
    }
    std::ofstream csv(out/"timing.csv");csv<<"edit,restartMs,firstPreviewMs,rebuilds,bytes,pipelines,textures,blas,tlas,updates\n";
    const int count=timing?15:6;
    for(int edit=1;edit<=count;++edit){
        const auto scene=snapshot(edit);
        const auto before=pt->statistics();
        if(!timing && edit==2){auto old=snapshot(0);require(pt->restart(old,settings),"Pending preparation failed");pt->renderPreview(1,true,false);}
        const auto start=std::chrono::steady_clock::now();bool rebuilt=false;
        if(!pt->restart(scene,settings)){require(baseline,"Directional update rebuilt backend");pt=std::make_unique<VulkanPathTracer>(root/"shaders/vulkan",scene,settings,!timing);rebuilt=true;}
        const auto restarted=std::chrono::steady_clock::now();
        require(pt->completedSamples()==0,"Lighting edit retained sample count");
        if(!timing){
            const auto& zero=pt->image();require(std::all_of(zero.sum.begin(),zero.sum.end(),[](glm::vec3 x){return x==glm::vec3(0);}),"Old light leaked into zero sample image");
            require(std::all_of(zero.sampleCounts.begin(),zero.sampleCounts.end(),[](unsigned n){return n==0;}),"Old sample counts retained");
            if(edit==3){std::atomic<bool> cancel{true};require(!pt->renderPass(&cancel,false),"Cancel published light frame");require(pt->restart(scene,settings),"Cancel recovery failed");}
        }
        require(pt->renderPreview(1,true,true),"Missing first light preview");
        const auto finished=std::chrono::steady_clock::now();const auto after=pt->statistics();
        csv<<edit<<','<<std::chrono::duration<double,std::milli>(restarted-start).count()<<','<<std::chrono::duration<double,std::milli>(finished-start).count()<<','<<rebuilt<<','<<after.allocatedBytes<<','<<after.pipelineCreations<<','<<after.textureUploads<<','<<after.blasBuilds<<','<<after.tlasBuilds<<','<<after.tlasUpdates<<'\n';csv.flush();
        if(!baseline){
            require(after.allocatedBytes==before.allocatedBytes && after.pipelineCreations==before.pipelineCreations && after.textureUploads==before.textureUploads,"Light edit allocated/uploaded resources");
            require(!after.blasBuilds && !after.tlasBuilds && !after.tlasUpdates,"Light edit changed AS");
        }
        if(!timing){
            converge();const auto raw=pt->image();
            require(!pt->temporalGuides().historyValid,"Old lighting Guide history remained valid");
            const auto filtered=pt->accumulatedImage();
            VulkanPathTracer fresh(root/"shaders/vulkan",scene,settings,true);fresh.setTemporalDenoise(true);fresh.setSpatialDenoise(true);while(fresh.completedSamples()<settings.samplesPerPixel)fresh.renderPreview(1,true,true);
            const auto& freshRaw=fresh.image();
            if(!rawEqual(raw,freshRaw)){
                pathtracer::writeRenderOutput(raw,pathtracer::RenderOutput::Beauty,out/"failed-reused",{pathtracer::RenderFileFormat::OpenExr});
                pathtracer::writeRenderOutput(freshRaw,pathtracer::RenderOutput::Beauty,out/"failed-fresh",{pathtracer::RenderFileFormat::OpenExr});
                const auto plane=[&](const char* name,const auto& a,const auto& b){std::size_t changed=0;double maximum=0;for(std::size_t i=0;i<a.size();++i)if(a[i]!=b[i]){++changed;const auto d=a[i]-b[i];if constexpr(std::is_arithmetic_v<std::decay_t<decltype(d)>>)maximum=std::max(maximum,std::abs(double(d)));else maximum=std::max(maximum,double(glm::length(d)));}std::cerr<<name<<" changed="<<changed<<" max="<<maximum<<'\n';};
                plane("sum",raw.sum,freshRaw.sum);plane("direct",raw.directSum,freshRaw.directSum);plane("indirect",raw.indirectSum,freshRaw.indirectSum);plane("normal",raw.normalSum,freshRaw.normalSum);plane("depth",raw.depthSum,freshRaw.depthSum);plane("albedo",raw.albedoSum,freshRaw.albedoSum);plane("moments",raw.luminanceSquaredSum,freshRaw.luminanceSquaredSum);plane("counts",raw.sampleCounts,freshRaw.sampleCounts);
            }
            require(rawEqual(raw,freshRaw),"Light restart Raw/AOV differs from cold render");
            require(rawEqual(filtered,fresh.accumulatedImage()),"Old lighting Temporal radiance retained");
            require(rawEqual(pt->spatialImage(),fresh.spatialImage()),"Light spatial output differs from cold render");
            if(edit==4){const auto bytes=pt->statistics().rawReadbackBytes;require(pt->renderPreview(2,true,true) && pt->completedSamples()==settings.samplesPerPixel,"Exposure restarted light sampling");require(rawEqual(raw,pt->image()) && pt->statistics().rawReadbackBytes==bytes,"Exposure altered light Raw");}
            for(auto output:{pathtracer::RenderOutput::Beauty,pathtracer::RenderOutput::Direct,pathtracer::RenderOutput::Indirect})pathtracer::writeRenderOutput(raw,output,out/("edit-"+std::to_string(edit)+"-"+std::to_string(int(output))),{pathtracer::RenderFileFormat::OpenExr,pathtracer::RenderFileFormat::Png});
            require(after.validationEnabled && after.synchronizationValidation && !pt->statistics().validationWarnings && !pt->statistics().validationErrors && !fresh.statistics().validationWarnings && !fresh.statistics().validationErrors,"Strict light validation diagnostics");
        }
    }
    if(!timing){
        const auto saved=pt->image();require(!pt->restart(snapshot(1,true),settings),"Environment resource edit entered directional fast path");require(rawEqual(saved,pt->image()),"Refused update changed old Raw");
        bool refused=false;try{pt->restart(snapshot(1,false,true),settings);}catch(const std::exception&){refused=true;}require(refused && rawEqual(saved,pt->image()),"Invalid light corrupted live Raw");
    }
    std::cout<<"Light update "<<(baseline?"BASELINE":"PASS")<<": edits="<<count<<" scene="<<scenePath<<" timing="<<timing<<" Core/Sync warnings="<<pt->statistics().validationWarnings<<" errors="<<pt->statistics().validationErrors<<'\n';return 0;
}
