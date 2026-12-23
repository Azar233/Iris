// Independent CPU triangle/texture oracle; no Vulkan coverage table is read back.
int alphaMaskAcceptance(const std::filesystem::path& root,const std::filesystem::path& out,bool captureOnly=false){
    using iris::vulkan::VulkanPathTracer;
    auto ground=std::make_shared<ModelData>(makeGroundPlaneData());
    auto leaf=std::make_shared<ModelData>(makeGroundPlaneData());
    TextureData texture;texture.name="Alpha checker";texture.cacheKey="alpha-oracle";texture.width=texture.height=2;
    texture.rgbaPixels={255,255,255,0,255,255,255,255,255,255,255,255,255,255,255,0};
    leaf->textures={texture};leaf->materials.push_back(MaterialData{});auto& material=leaf->materials[0];material.alphaMode=MaterialAlphaMode::Mask;
    material.alphaCutoff=.43f;material.baseColorFactor.a=.8f;material.baseColorTextureIndex=0;material.doubleSided=true;
    auto filler=std::make_shared<ModelData>(makeGroundPlaneData());
    filler->meshes[0].indices.clear();for(int i=0;i<115000;++i)filler->meshes[0].indices.insert(filler->meshes[0].indices.end(),{0,2,1,0,3,2});
    filler->meshes[0].submeshes[0].indexCount=static_cast<unsigned>(filler->meshes[0].indices.size());
    pathtracer::RenderSettings settings;settings.width=320;settings.height=180;settings.samplesPerPixel=2;settings.maxDepth=1;settings.seed=20261026;settings.nextEventEstimation=true;
    const auto snapshot=[&](int mode,bool indexed=false,float shift=0,bool cast=true,bool emissionOnly=false,unsigned casterMask=3){
        pathtracer::SnapshotCamera camera;camera.position=mode==1?glm::vec3(0,-5,0):glm::vec3(6,5,9);
        camera.view=glm::lookAt(camera.position,glm::vec3(0),mode==1?glm::vec3(0,0,1):glm::vec3(0,1,0));camera.verticalFieldOfViewRadians=glm::radians(58.f);
        camera.aspectRatio=float(settings.width)/settings.height;camera.projection=glm::perspective(camera.verticalFieldOfViewRadians,camera.aspectRatio,.1f,100.f);
        pathtracer::SceneSnapshotLighting light;light.environment.backgroundColor=glm::vec3(emissionOnly?0.f:.125f);light.environment.intensity=0;light.directional.direction=glm::normalize(glm::vec3(.5f,-1,0));light.directional.radiance=glm::vec3(emissionOnly?0.f:2.f);
        pathtracer::SceneSnapshotBuilder b(camera,light);
        if(mode==0)b.addModel(ground,1,"receiver",glm::mat4(1));
        b.addModel(leaf,0x1234567887654321ULL,"mask",glm::translate(glm::mat4(1),glm::vec3(shift,2,0))*glm::scale(glm::mat4(1),glm::vec3(-.65f,1,.55f)),glm::vec3(1),cast && (casterMask&1U));
        if(mode==0)b.addModel(leaf,3,"stacked mask",glm::translate(glm::mat4(1),glm::vec3(-1,1.2f,.2f))*glm::scale(glm::mat4(1),glm::vec3(.4f,1,.4f)),glm::vec3(1),cast && (casterMask&2U));
        if(indexed)b.addModel(filler,4,"offscreen indexed filler",glm::translate(glm::mat4(1),glm::vec3(10000,0,0)));
        return b.finish();
    };
    if(captureOnly){
        VulkanPathTracer pt(root/"shaders/vulkan",snapshot(0,true),settings,true);
        pt.setTemporalDenoise(true);pt.setSpatialDenoise(true);pt.setTemporalFrame(0,30,true);
        require(pt.renderPreview(1,true,true) && pt.completedSamples()==1,"Mask capture chain failed");
        require(std::string(pt.raygenShaderName())=="pt-mask.indexed.rgen.spv" && !pt.statistics().rawReadbackBytes && !pt.statistics().guideReadbackBytes,"Mask capture changed layout/readback");
        require(pt.statistics().validationEnabled && pt.statistics().synchronizationValidation && !pt.statistics().validationWarnings && !pt.statistics().validationErrors,"Mask capture Strict Core/Sync failed");
        std::cout<<"Indexed Alpha Mask capture chain PASS; Core/Sync warnings=0 errors=0\n";return 0;
    }
    unsigned guideChecked=0,rawChecked=0,shadowChecked=0,holes=0,blocked=0;
    for(int lifetime=0;lifetime<2;++lifetime)for(int mode=0;mode<7;++mode){
        material.doubleSided=mode!=2 && mode!=6;material.alphaCutoff=.43f;material.baseColorFactor.a=.8f;
        leaf->meshes[0].submeshes={{"mask",0,6,0}};
        if(mode==5)leaf->meshes[0].submeshes={{"mask",0,3,0},{"opaque",3,3,1}};
        leaf->textures[0]=texture;
        const bool back=mode==1 || mode==2;
        if(mode==3 || mode==4){for(std::size_t i=3;i<leaf->textures[0].rgbaPixels.size();i+=4)leaf->textures[0].rgbaPixels[i]=255;
            material.baseColorFactor.a=.5f;material.alphaCutoff=.5f;if(mode==4)material.alphaCutoff=std::nextafter(material.alphaCutoff,1.f);}
        const auto scene=snapshot(back?1:0,mode==0 && lifetime==1);
        const auto oracleScene=snapshot(back?1:0);const auto triangles=pathtracer::buildWorldTriangles(oracleScene);
        const pathtracer::CpuTexture alphaTexture(leaf->textures[0]);
        const auto intersect=[&](const pathtracer::Ray& ray,pathtracer::SurfaceInteraction& closest,bool shadow){
            bool found=false;
            for(const auto& t:triangles){
                if(shadow && !oracleScene.instances()[t.instanceIndex].castsShadow)continue;
                pathtracer::SurfaceInteraction hit;if(!pathtracer::intersectTriangle(ray,t,hit) || hit.t>=closest.t)continue;
                if((t.assetIndex!=0 || back) && t.materialIndex==0){
                    if(!material.doubleSided && !hit.frontFace)continue;
                    if(material.baseColorFactor.a*alphaTexture.sampleRepeatBilinear(hit.texCoord).a<material.alphaCutoff)continue;
                }
                closest=hit;found=true;
            }
            return found;
        };
        VulkanPathTracer pt(root/"shaders/vulkan",scene,settings,true);
        if(mode==0 && lifetime==1)require(std::string(pt.raygenShaderName())=="pt-mask.indexed.rgen.spv","Mask indexed path was not selected");
        require(pt.renderPreview(1,true,true),"Masked preview failed");const auto raw=pt.image();
        const auto guides=pt.temporalGuides();const auto inv=glm::inverse(scene.camera().view);
        const auto mixBits=[](std::uint32_t x){x^=x>>16;x*=0x7feb352dU;x^=x>>15;x*=0x846ca68bU;return x^(x>>16);};
        for(unsigned y=0;y<settings.height;++y)for(unsigned x=0;x<settings.width;++x){
            const auto index=y*settings.width+x;std::uint32_t state=mixBits(settings.seed^mixBits(index)^mixBits(0x9e3779b9U));
            const float jx=float(mixBits(state+=0x9e3779b9U)>>8)*(1.f/16777216),jy=float(mixBits(state+=0x9e3779b9U)>>8)*(1.f/16777216);
            const auto ray=[&](float dx,float dy){return pathtracer::Ray{scene.camera().position,glm::normalize(glm::mat3(inv)*glm::vec3((2*(x+dx)/settings.width-1)*scene.camera().aspectRatio*std::tan(scene.camera().verticalFieldOfViewRadians*.5f),(1-2*(y+dy)/settings.height)*std::tan(scene.camera().verticalFieldOfViewRadians*.5f),-1))};};
            pathtracer::SurfaceInteraction center;const bool centerHit=intersect(ray(.5f,.5f),center,false);const auto& g=guides.pixels[index];
            if(((static_cast<unsigned>(g.normal.w)&1U)!=0)!=centerHit)std::cerr<<"Mask mismatch mode="<<mode<<" pixel="<<x<<","<<y<<" CPUhit="<<centerHit<<" GPUentity="<<g.identity.x<<" UV="<<center.texCoord.x<<","<<center.texCoord.y<<"\n";
            require(((static_cast<unsigned>(g.normal.w)&1U)!=0)==centerHit,"Alpha Guide hole coverage differs from CPU oracle");
            if(centerHit){const auto entity=oracleScene.instances()[center.instanceIndex].entityId;
                require(g.identity.x==static_cast<unsigned>(entity) && g.identity.y==static_cast<unsigned>(entity>>32) && g.identity.w==static_cast<unsigned>(center.materialIndex+1) && g.previousNormal.w==float(center.instanceIndex+1),"Alpha Guide instance identity drift");
                const float depth=-(scene.camera().view*glm::vec4(center.position,1)).z;require(std::abs(g.motionDepth.z-depth)<.0002f,"Alpha Guide depth drift");}
            ++guideChecked;
            pathtracer::SurfaceInteraction hit;const auto primary=ray(jx,jy);const bool found=intersect(primary,hit,false);
            if(raw.primaryHitCount[index]!=(found?1U:0U))std::cerr<<"RT mismatch mode="<<mode<<" pixel="<<x<<","<<y<<" CPUhit="<<found<<" GPUhit="<<raw.primaryHitCount[index]<<" UV="<<hit.texCoord.x<<","<<hit.texCoord.y<<" front="<<hit.frontFace<<"\n";
            require(raw.primaryHitCount[index]==(found?1U:0U),"Alpha RT primary coverage differs from CPU oracle");++rawChecked;
            if(found){require(std::abs(raw.depthSum[index]-hit.t)<.0003f,"Alpha RT accepted a rejected foreground triangle");
                if(!back && hit.instanceIndex==0){pathtracer::SurfaceInteraction occluder;
                    const pathtracer::Ray shadow{hit.position+glm::vec3(0,.0001f,0),glm::normalize(-scene.lighting().directional.direction),.00005f,1e30f};
                    const bool occluded=intersect(shadow,occluder,true);
                    const bool black=glm::length(raw.directSum[index])<1e-7f;require(black==occluded,"Alpha RT shadow ignores cutout or blocks a hole");++shadowChecked;holes+=!occluded;blocked+=occluded;}}
        }
        if(mode==0){
            iris::vulkan::VulkanRaster raster(root/"shaders/vulkan",true);
            const auto visibility=raster.render(scene,settings.width,settings.height,1,true,false,true,true);
            require(visibility==raster.render(scene,settings.width,settings.height,1,true,false,true,true),"Warm masked RQ changed output");
            require(!raster.statistics().blasBuilds && !raster.statistics().tlasBuilds,"Warm masked RQ rebuilt AS");
            unsigned checked=0,shadowed=0;
            const auto blockedAt=[&](glm::vec3 p){pathtracer::SurfaceInteraction h;return intersect({p+glm::vec3(0,.002f,0),glm::normalize(-scene.lighting().directional.direction),.001f,100000},h,true);};
            for(unsigned y=0;y<settings.height;++y)for(unsigned x=0;x<settings.width;++x){
                const auto dir=glm::normalize(glm::mat3(inv)*glm::vec3((2*(x+.5f)/settings.width-1)*scene.camera().aspectRatio*std::tan(scene.camera().verticalFieldOfViewRadians*.5f),(1-2*(y+.5f)/settings.height)*std::tan(scene.camera().verticalFieldOfViewRadians*.5f),-1));
                const pathtracer::Ray ray{scene.camera().position,dir};pathtracer::SurfaceInteraction primary;
                if(!intersect(ray,primary,false) || primary.instanceIndex!=0)continue;
                if(std::abs(primary.position.x)>3.9f || std::abs(primary.position.z)>3.9f)continue;
                // The raster primary uses mip filtering; only compare receiver pixels
                // outside every projected leaf triangle, independent of primary LOD.
                bool leafInFront=false;for(const auto& t:triangles){pathtracer::SurfaceInteraction h;if(t.instanceIndex!=0 && pathtracer::intersectTriangle(ray,t,h) && h.t<primary.t)leafInFront=true;}
                if(leafInFront)continue;
                const bool shadow=blockedAt(primary.position);bool boundary=false;
                for(const auto delta:{glm::vec3(.01f,0,0),glm::vec3(-.01f,0,0),glm::vec3(0,0,.01f),glm::vec3(0,0,-.01f)})boundary|=blockedAt(primary.position+delta)!=shadow;
                if(boundary)continue;
                if(visibility[(y*settings.width+x)*4]!=(shadow?0:255))std::cerr<<"RQ mismatch "<<x<<","<<y<<" world="<<primary.position.x<<","<<primary.position.y<<","<<primary.position.z<<" shadow="<<shadow<<" value="<<unsigned(visibility[(y*settings.width+x)*4])<<"\n";
                require(visibility[(y*settings.width+x)*4]==(shadow?0:255),"Masked RQ visibility differs from CPU cutout oracle");++checked;shadowed+=shadow;
            }
            require(checked>50 && shadowed>5,"Masked RQ oracle lacks receiver/shadow coverage");
            const auto noCaster=raster.render(snapshot(0,false,0,false),settings.width,settings.height,1,true,false,true,true);
            require(noCaster!=visibility,"Masked castsShadow=false was ignored");
            const float savedCutoff=material.alphaCutoff;material.alphaCutoff=.99f;
            const auto noCoverage=raster.render(snapshot(0),settings.width,settings.height,1,true,false,true,true);material.alphaCutoff=savedCutoff;
            require(noCoverage!=visibility,"Masked RQ material change retained stale alpha table");
            require(visibility==raster.render(snapshot(0,mode==0 && lifetime==1),settings.width,settings.height,1,true,false,true,true),"Masked RQ restore drift");
            raster.render(snapshot(0,mode==0 && lifetime==1,.2f),settings.width,settings.height,1,true,false,true,true);
            require(!raster.statistics().blasBuilds && raster.statistics().tlasUpdates==1,"Masked RQ rigid pose rebuilt BLAS");
            raster.render(scene,640,360,1,true,false,true,true);
            require(visibility==raster.render(scene,settings.width,settings.height,1,true,false,true,true),"Masked RQ resize round trip drift");
            require(!raster.statistics().validationWarnings && !raster.statistics().validationErrors,"Masked RQ Core/Sync diagnostics");
            std::cout<<"Alpha RQ CPU oracle checked="<<checked<<" blocked="<<shadowed<<" warm/mutation/caster/rigid/resize PASS\n";
            pt.setTemporalDenoise(true);pt.setSpatialDenoise(true);pt.setTemporalFrame(0,30,true);
            require(pt.renderPreview(1,true,true) && pt.completedSamples()==2,"Masked denoise chain changed sample count");
            const auto before=pt.image().sum;const float cutoff=material.alphaCutoff;material.alphaCutoff=.9f;
            require(!pt.restart(snapshot(0),settings) && pt.image().sum==before,"Mask material mutation reused stale coverage");material.alphaCutoff=cutoff;
            require(pt.restart(snapshot(0,mode==0 && lifetime==1,.2f),settings),"Masked rigid restart failed");
            pt.setTemporalFrame(1,30);require(pt.renderPreview(1,true,true),"Masked moving preview failed");
            std::atomic<bool> stop{true};pt.renderPreview(1,true,false);pt.renderPass(&stop,false);
            require(pt.restart(snapshot(0,mode==0 && lifetime==1),settings) && pt.renderPreview(1,true,true) && pt.completedSamples()==1,"Masked pending cancel/restart leaked samples");
        }
        require(!pt.statistics().validationWarnings && !pt.statistics().validationErrors && pt.statistics().synchronizationValidation,"Mask RT/Guide Core/Sync diagnostics");
        pathtracer::writeRenderOutput(pt.image(),pathtracer::RenderOutput::Beauty,out/("mask-"+std::to_string(lifetime)+"-"+std::to_string(mode)),{pathtracer::RenderFileFormat::Png,pathtracer::RenderFileFormat::OpenExr});
        std::cout<<"Alpha mode="<<mode<<" lifetime="<<lifetime<<" primary/Guide/shadow PASS\n";
    }
    require(holes>100 && blocked>100 && shadowChecked>1000,"Alpha shadow oracle lacks lit/blocked samples");
    material.doubleSided=true;material.emissiveFactor=glm::vec3(10);material.baseColorFactor.a=0;material.alphaCutoff=.43f;
    {
        VulkanPathTracer emptyEmitter(root/"shaders/vulkan",snapshot(0,false,0,true,true),settings,true);
        require(emptyEmitter.renderPreview(1,true,true),"Masked emitter did not render");
        for(const auto& p:emptyEmitter.image().sum)require(glm::length(p)<1e-7f,"Rejected masked emitter still contributed NEE energy");
        require(!emptyEmitter.statistics().validationWarnings && !emptyEmitter.statistics().validationErrors,"Masked emitter Core/Sync diagnostics");
    }
    material.baseColorFactor.a=1;for(std::size_t i=3;i<leaf->textures[0].rgbaPixels.size();i+=4)leaf->textures[0].rgbaPixels[i]=255;
    {
        VulkanPathTracer coveredEmitter(root/"shaders/vulkan",snapshot(0,false,0,true,true),settings,true);
        require(coveredEmitter.renderPreview(1,true,true),"Covered emitter did not render");
        double energy=0;for(const auto& p:coveredEmitter.image().sum)energy+=glm::length(p);require(energy>100,"Masked emitter oracle lacks positive energy control");
    }
    material.doubleSided=false;
    {
        VulkanPathTracer front(root/"shaders/vulkan",snapshot(1,false,0,true,true),settings,true);
        require(front.renderPreview(1,true,true),"Mirrored single-sided front failed");unsigned hits=0;
        const auto& image=front.image();for(std::size_t i=0;i<image.sum.size();++i)if(image.primaryHitCount[i]){++hits;require(glm::length(image.sum[i]-glm::vec3(10))<1e-5f,"Accepted mirrored Mask front lost its emission");}
        require(hits>100,"Mirrored Mask front oracle lacks coverage");
        VulkanPathTracer back(root/"shaders/vulkan",snapshot(2,false,0,true,true),settings,true);
        require(back.renderPreview(1,true,true),"Mirrored single-sided back failed");
        for(const auto& p:back.image().sum)require(glm::length(p)<1e-7f,"Mirrored Mask back emitted through single-sided culling");
        const auto receiverScene=snapshot(0,false,0,true,true);
        VulkanPathTracer receiver(root/"shaders/vulkan",receiverScene,settings,true);
        require(receiver.renderPreview(1,true,true),"Mirrored masked emitter NEE failed");unsigned lit=0;
        const auto& raw=receiver.image();const auto inverse=glm::inverse(receiverScene.camera().view);
        const auto mix=[](std::uint32_t x){x^=x>>16;x*=0x7feb352dU;x^=x>>15;x*=0x846ca68bU;return x^(x>>16);};
        for(unsigned y=0;y<settings.height;++y)for(unsigned x=0;x<settings.width;++x){
            const auto i=y*settings.width+x;std::uint32_t state=mix(settings.seed^mix(i)^mix(0x9e3779b9U));
            const float jx=float(mix(state+=0x9e3779b9U)>>8)*(1.f/16777216),jy=float(mix(state+=0x9e3779b9U)>>8)*(1.f/16777216);
            const auto direction=glm::normalize(glm::mat3(inverse)*glm::vec3((2*(x+jx)/settings.width-1)*receiverScene.camera().aspectRatio*std::tan(receiverScene.camera().verticalFieldOfViewRadians*.5f),(1-2*(y+jy)/settings.height)*std::tan(receiverScene.camera().verticalFieldOfViewRadians*.5f),-1));
            const float height=receiverScene.camera().position.y+direction.y*raw.depthSum[i];
            lit+=raw.primaryHitCount[i] && std::abs(height)<.001f && glm::length(raw.sum[i])>1e-6f;
        }
        std::cout<<"Masked receiver count="<<lit<<std::endl;
        if(lit<=100){
            unsigned printed=0;for(std::size_t i=0;i<raw.directSum.size() && printed<6;++i)if(raw.directSum[i].y>0 && raw.directSum[i].x>0){std::cerr<<"emitter direct diagnostic pixel="<<i<<" values="<<raw.directSum[i].x<<","<<raw.directSum[i].y<<","<<raw.directSum[i].z<<"\n";++printed;}
            VulkanPathTracer unoccluded(root/"shaders/vulkan",snapshot(0,false,0,false,true),settings,true);unoccluded.renderPreview(1,true,true);
            double energy=0;unsigned positive=0;for(const auto& p:unoccluded.image().sum){energy+=glm::length(p);positive+=glm::length(p)>1e-6f;}
            std::cerr<<"Masked emitter diagnostic lit receivers="<<lit<<" shadowRays="<<raw.statistics.shadowRays<<" no-caster energy="<<energy<<" positive="<<positive<<"\n";
            for(unsigned mask:{1U,2U}){VulkanPathTracer probe(root/"shaders/vulkan",snapshot(0,false,0,true,true,mask),settings,true);probe.renderPreview(1,true,true);unsigned count=0;double sum=0;for(const auto& p:probe.image().sum){count+=glm::length(p)>1e-6f;sum+=glm::length(p);}std::cerr<<"casterMask="<<mask<<" positive="<<count<<" energy="<<sum<<"\n";}
        }
        require(lit>100,"Mirrored Mask emitter failed to illuminate the receiver");
        for(const auto* pt:{&front,&back,&receiver})require(!pt->statistics().validationWarnings && !pt->statistics().validationErrors,"Mirrored Mask emitter Core/Sync diagnostics");
    }
    {
        const auto missing=out/"missing-any-hit";std::filesystem::create_directories(missing);
        for(const auto* file:{"pt-mask.rgen.spv","pt-mask.indexed.rgen.spv","pt.rmiss.spv","pt.rchit.spv"})std::filesystem::copy_file(root/"shaders/vulkan"/file,missing/file);
        bool refused=false;try{VulkanPathTracer invalid(missing,snapshot(0),settings,true);}catch(const std::exception& e){refused=std::string(e.what()).find("pt-mask.rahit.spv")!=std::string::npos;}
        require(refused,"Missing any-hit program silently used opaque coverage");
    }
    std::cout<<"Masked emitter NEE zero/positive controls and missing any-hit refusal PASS\n";
    std::cout<<"Alpha Mask RT/Guide PASS: centers="<<guideChecked<<" jittered="<<rawChecked<<" shadows="<<shadowChecked<<" holes="<<holes<<" blocked="<<blocked<<"; Core/Sync warnings=0 errors=0\n";
    return 0;
}
