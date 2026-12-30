// Real logged origins, axes, current projection, jitter and all 16
// no-AA ClipToPrevious terms. The missing AA matrix, XR history, resources,
// completions and HUD classification below are synthetic test fixtures.
namespace md=rcvr::fg::metadata;
struct LoggedPose {
    md::View views[2]{};
    md::world::Sample world[2]{};
    uint32_t mask[2]{};
    LoggedPose(const wchar_t* file,unsigned at,const ps::Candidate& scene){
        FILE* log=_wfopen(file,L"rb");REQUIRE(log);
        char line[8192];
        while(std::fgets(line,sizeof(line),log)){
            unsigned frame{},eye{},ue{};
            auto* p=std::strstr(line,"RCVR_");
            if(!p||std::sscanf(p,"RCVR_%*s f=%u eye=%u ue=%u",&frame,&eye,&ue)!=3||frame!=at)continue;
            REQUIRE(eye<2);
            auto& m=world[eye];auto& v=views[eye];
            REQUIRE(!mask[eye]||v.frame==ue);v.frame=ue;
            auto read=[&](const char* key,auto* out,unsigned n){
                auto* x=std::strstr(p,key);REQUIRE(x);x+=std::strlen(key);
                for(unsigned j=0;j<n;++j){
                    char* end{};double value=std::strtod(x,&end);
                    REQUIRE(end&&end!=x&&std::isfinite(value)&&(j+1==n||*end==','));
                    out[j]=static_cast<std::remove_reference_t<decltype(*out)>>(value);
                    if(j+1<n)x=end+1;
                }
            };
            if(std::strstr(p,"RCVR_CAMERA ")){
                float scale[2]{};
                read(" jitter=",v.jitterPx,2);read(" prev=",v.jitter+2,2);
                read(" proj=",scale,2);read(" near=",&v.projectionNoAA.v[3][2],1);
                v.projectionNoAA.v[0][0]=scale[0];v.projectionNoAA.v[1][1]=scale[1];
                v.projectionNoAA.v[2][3]=1;mask[eye]|=1;
            }
            if(std::strstr(p,"RCVR_RIG ")){
                unsigned origin{};read(" origin=",&origin,1);m.origin=md::world::Origin(origin);
                read(" pos=",m.position,3);read(" right=",m.axis[0],3);
                read(" up=",m.axis[1],3);read(" forward=",m.axis[2],3);
                if(std::strstr(p," motion=")){
                    float movement[4]{};read(" motion=",movement,4);
                    REQUIRE(movement[0]==0||movement[0]==1);
                    m.hasMovement=movement[0]!=0;
                    if(m.hasMovement)std::memcpy(m.movement,movement+1,sizeof(m.movement));
                }
                if(m.origin==md::world::Origin::relativeZeroTile)for(auto& x:m.position)x=float(x);
                mask[eye]|=2;
            }
            if(std::strstr(p,"RCVR_CLIP ")){
                float a[16]{};read(" m=",a,16);std::memcpy(v.toPrevious.v,a,sizeof(a));mask[eye]|=4;
            }
        }
        REQUIRE(!std::fclose(log));
        for(unsigned i=0;i<2;++i){
            REQUIRE(mask[i]==7);
            auto& v=views[i];v.region={scene.x*i,0,scene.width,scene.height};
            v.projection=v.projectionNoAA;
            for(unsigned k=0;k<2;++k){
                v.jitter[k]=v.jitterPx[k]*(k?-2.f:2.f)/float(k?scene.height:scene.width);
                v.projection.v[2][k]+=v.jitter[k];
            }
            v.toPreviousAA=v.toPrevious;
            auto& b=v.toPreviousAA.v;
            for(unsigned k=0;k<4;++k)b[3][k]-=v.jitter[0]*b[0][k]+v.jitter[1]*b[1][k];
            for(unsigned j=0;j<4;++j)for(unsigned k=0;k<2;++k)b[j][k]+=v.jitter[k+2]*b[j][3];
            world[i].observation=v;
        }
    }
};
#ifndef RCVR_COLOR_FULL
void replayWorld(const wchar_t* file,bool ub=false){
    Capture capture(ub);
    auto& h=capture.h;
    std::unique_ptr<host::ViewHistory> history(new host::ViewHistory{});
    md::Confirmed prior{};
    md::world::Origin previous{};
    using Model=host::FamilyOptics::Model;
    const auto model=ub?Model::unfinishedBusiness:Model::rogueCity;
    for(unsigned sample=0;sample<2;sample++){
        LoggedPose measured(file,36+sample,h.scene);
        auto s=h.next(Pattern::good,{},sample);
        s.color.image={};s.pose={};s.views={};
        s.color.sceneFrame=s.z.sceneFrame=s.mv.sceneFrame=s.rgb.sceneFrame=measured.views[0].frame;
        s.color.sequence=s.z.poseSequence=s.mv.poseSequence=s.rgb.poseSequence=300+sample;
        auto& e=history->entries[s.color.sequence&255];
        e.predicted=1000000000+sample*27777778;e.seq=s.color.sequence;
        e.head={0,0,0,0,0,0,true};
        for(unsigned eye=0;eye<2;++eye){
            e.camera[eye]={0,eye?3.2:-3.2,0,0,0,0,true};
            e.crop[eye]={0,host::FamilyOptics::topGuard,1,1};
            e.eyes[eye]={XR_TYPE_VIEW};
            e.eyes[eye].pose.orientation.w=1;
            e.eyes[eye].pose.position.x=eye?.032f:-.032f;
        }
        const uint64_t queues[]={s.passes.queue,s.passes.queue};
        md::CameraPair pair{};
        REQUIRE(md::capturePair(s.passes,s.frame,measured.views,queues,3,false,pair));
        capture.submit(h.ordinal);
        auto offer=[&]{return h.inbox.offerMeasured(s,h.config,pair,measured.world,*history,e.predicted+20000000,model);};
        auto saved=e.seq;
        e.seq+=256;REQUIRE(offer()==E_INVALIDARG);e.seq=saved;
        auto right=measured.world[1];measured.world[1]=measured.world[0];
        REQUIRE(offer()==E_INVALIDARG);measured.world[1]=right;
        OK(offer());h.finish(true);
        VendorPacket pkt{};REQUIRE(h.inbox.acquire(pkt));
        REQUIRE(pkt.origin==measured.world[0].origin&&pkt.camera.renderedSeq==s.color.sequence);
        md::Confirmed next{};
        REQUIRE(host::transferVendorPacket(pkt,model,h.config,sample?&prior:nullptr,previous,next)==md::Status::ok);
        if(sample){
            for(unsigned eye=0;eye<2;eye++)REQUIRE(!std::memcmp(
                pkt.atlas.cameras[eye].clipToPrevious,measured.views[eye].toPrevious.v,sizeof(md::Matrix)));
            auto invalid=pkt;invalid.camera.world[0].x+=.25;
            md::Confirmed tmp{};
            REQUIRE(host::transferVendorPacket(invalid,model,h.config,&prior,previous,tmp)!=md::Status::ok);
        }
        prior=next;previous=pkt.origin;
        capture.assertBusy();capture.readPixels(pkt.atlas.color.resource);
        h.inbox.release(pkt.camera.stamp);capture.assertFree();
        std::printf("PASS world %s UE=%u XR fixture=%u clip=%s\n",ub?"UB":"RC",
            s.color.sceneFrame,e.seq,sample?"both eyes x16":"warmup");
    }
    OK(h.inbox.close());OK(capture.writer.retire());
}
#endif
