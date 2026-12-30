// CPU geometry replay. Reported projection scale, jitter, world poses and all
// 16 no-AA transform coefficients come from the trace. In sync mode actual
// post markers select RCVR_HISTORY. XR callbacks and queue tickets are fixtures.
struct Logged {
    struct Eye {
        w::Sample world{};
        md::View view{};
        unsigned seen{};
    } eyes[2];
    unsigned x{},width{},height{},tw{},th{},kind{};
    unsigned dev{},chain{},gen{},source{},depth{},mv{},rgb{};
    unsigned display{},format{};
};
template<typename T>
bool extract(const char* line,const char* key,T* out,unsigned n){
    auto* value=std::strstr(line,key);
    if(!value)return false;
    value+=std::strlen(key);
    for(unsigned i=0;i<n;++i){
        char* end{};
        auto x=std::strtod(value,&end);
        if(value==end||!std::isfinite(x)||(i+1<n&&*end!=','))return false;
        out[i]=T(x);
        if(i+1<n)value=end+1;
    }
    return true;
}
struct Recorded {
    unsigned first{},firstSample{},sequence[2]{},reads[2]{},resource[2]{};
    PairInfo poses[2]{};
    void load(const wchar_t* file){
        CHECK(first<UINT32_MAX-1&&sequence[0]&&sequence[1]);
        auto* f=_wfopen(file,L"rb");CHECK(f);
        char line[8192];
        while(std::fgets(line,sizeof(line),f)){
            auto* p=std::strstr(line,"RCVR_HISTORY ");
            if(!p)continue;
            unsigned id{};long long ns{};
            CHECK(std::sscanf(p,"RCVR_HISTORY seq=%u ns=%lld",&id,&ns)==2);
            if(id!=sequence[0]&&id!=sequence[1])continue;
            PairInfo x{};x.seq=id;x.predicted=ns;
            auto* begin=std::strstr(p," ns=");CHECK(begin);
            auto* args=std::strchr(begin+4,' ');CHECK(args);
            std::istringstream input(args);
            for(auto* c:{&x.head,&x.camera[0],&x.camera[1]}){
                CHECK(input>>c->x>>c->y>>c->z>>c->pitch>>c->yaw>>c->roll);
                c->valid=true;
            }
            for(unsigned i=0;i<2;++i){
                auto& eye=x.eyes[i];eye.type=XR_TYPE_VIEW;
                auto& a=eye.pose.position;auto& b=eye.pose.orientation;auto& v=eye.fov;
                CHECK(input>>a.x>>a.y>>a.z>>b.x>>b.y>>b.z>>b.w>>v.angleLeft>>v.angleRight>>v.angleUp>>v.angleDown);
                Projection validation{};
                CHECK(rcvr::optics({v.angleLeft,v.angleRight,v.angleUp,v.angleDown},validation));
                x.crop[i]={0,FamilyOptics::topGuard,1,1};
            }
            std::string extra;CHECK(!(input>>extra));
            for(unsigned i=0;i<2;++i)if(sequence[i]==id){CHECK(!poses[i].seq);poses[i]=x;}
        }
        CHECK(!std::fclose(f));
        for(unsigned i=0;i<2;++i){
            std::printf("Post %u f=%u fullSeq=%u history=%s predictedNs=%lld\n",firstSample+i,first+i,sequence[i],
                        poses[i].seq?"found":"missing",static_cast<long long>(poses[i].predicted));
            CHECK(poses[i].seq&&poses[i].predicted>0);
        }
        std::fflush(stdout);
        VendorPoseClock check{};XrDuration elapsed{};
        CHECK(check.advance(1,poses[0].predicted,elapsed));
        if(!check.advance(1,poses[1].predicted,elapsed)){
            std::fprintf(stderr,"SYNC REJECT post%u=%u, post%u=%u. Pose time did not advance. A later UE frame alone cannot advance XR history.\n",
                         firstSample,sequence[0],firstSample+1,sequence[1]);
            std::exit(2);
        }
        CHECK(poses[1].predicted>poses[0].predicted&&uint32_t(sequence[1]-sequence[0])<0x80000000u);
    }
    // Independent diagnostic for a stationary player in the QA sequences.
    // A real player or vehicle may move or turn in the level, so never use
    // this as a runtime filter on the HMD-to-world transformation.
    void compare(const lens::Frame& old,const lens::Frame& next)const{
        for(unsigned i=0;i<2;++i){
            lens::math::Basis earlier{},current{},before{},after{};
            CHECK(lens::math::basis(old.pair.camera[i],earlier)&&lens::math::basis(next.pair.camera[i],current));
            CHECK(lens::math::basis(old.world[i],before)&&lens::math::basis(next.world[i],after));
            auto tracked=lens::math::changeView(current,earlier);
            auto observed=lens::math::changeView(after,before);
            double mm2=0.,rot2=0.;
            for(unsigned k=0;k<4;++k)for(unsigned j=0;j<3;++j){
                auto d=tracked.m[k][j]-observed.m[k][j];
                if(k==3)mm2+=100.*d*d;
                else rot2+=d*d;
            }
            auto degrees=detail::degrees(2.*std::asin(std::min(1.,std::sqrt(rot2/8.))));
            std::printf("Host vs UE relative motion eye=%u translationErrorMm=%.9g rotationErrorDeg=%.9g "
                        "(diagnostic for fixed game origin)\n",i,std::sqrt(mm2),degrees);
        }
    }
    void observe(const char* line){
        if(!std::strstr(line," plane=post "))return;
        unsigned i{},frame{},serial{};
        CHECK(extract(line," sample=",&i,1));
        if(i<firstSample||i>firstSample+1)return;
        i-=firstSample;
        CHECK(extract(line," frame=",&frame,1)&&frame==first+i&&extract(line," serial=",&serial,1)&&serial&&
              std::strstr(line," hr=00000000"));
        unsigned bit=std::strstr(line,"RCVR_READ record ")?1u:std::strstr(line,"RCVR_READ signal ")?2u:
                     std::strstr(line,"RCVR_READ save ")?4u:0u;
        CHECK(bit&&!(reads[i]&bit)&&(!resource[i]||resource[i]==serial));
        reads[i]|=bit;resource[i]=serial;
    }
};
void replay(const wchar_t* file,Recorded* records=nullptr){
    auto* log=_wfopen(file,L"rb");CHECK(log);
    std::map<unsigned,Logged> frames;
    std::map<unsigned,Logged> geometry;
    char text[8192];
    while(std::fgets(text,sizeof(text),log)){
        unsigned i{},eye{},ue{};
        if(records&&std::strstr(text,"RCVR_READ "))records->observe(text);
        auto* candidate=std::strstr(text,"RCVR_CANDIDATE ");
        if(candidate){
            unsigned chain{};CHECK(extract(text," chain=",&chain,1));
            auto& s=geometry[chain];auto* layout=std::strstr(text,"view=");
            CHECK(layout&&std::sscanf(layout,"view=%ux%u tex=%ux%u rightX=%u layout=%u",
                &s.width,&s.height,&s.tw,&s.th,&s.x,&s.kind)==6);
            continue;
        }
        if(std::strstr(text,"RCVR_COLOR ")&&std::strstr(text," display=4224x2376 ")){
            unsigned chain{};
            CHECK(extract(text," f=",&i,1)&&extract(text," chain=",&chain,1));
            if(geometry.count(chain)){
                auto& s=frames[i];s=geometry[chain];s.chain=chain;
                CHECK(extract(text," dev=",&s.dev,1)&&extract(text," gen=",&s.gen,1)&&extract(text," src=",&s.source,1));
                CHECK(extract(text," resource=",&s.display,1)&&extract(text," fmt=",&s.format,1));
            }
            continue;
        }
        if(std::strstr(text,"RCVR_BIND ")&&std::strstr(text," status=0 ")){
            CHECK(extract(text," f=",&i,1));
            auto& s=frames[i];
            CHECK(extract(text," depth=",&s.depth,1)&&extract(text," mv=",&s.mv,1)&&extract(text," rgb=",&s.rgb,1));
            continue;
        }
        bool camera=std::strstr(text,"RCVR_CAMERA "),rig=std::strstr(text,"RCVR_RIG "),clip=std::strstr(text,"RCVR_CLIP ");
        if(!(camera||rig||clip))continue;
        CHECK(extract(text," f=",&i,1)&&extract(text," eye=",&eye,1)&&eye<2&&extract(text," ue=",&ue,1));
        auto& e=frames[i].eyes[eye];auto& v=e.view;auto& m=e.world;
        CHECK(!e.seen||v.frame==ue);v.frame=ue;
        if(camera){
            float scale[2]{};
            CHECK(extract(text," jitter=",v.jitterPx,2)&&extract(text," prev=",v.jitter+2,2));
            CHECK(extract(text," proj=",scale,2)&&extract(text," near=",&v.projectionNoAA.v[3][2],1));
            v.projectionNoAA.v[0][0]=scale[0];v.projectionNoAA.v[1][1]=scale[1];v.projectionNoAA.v[2][3]=1;
            e.seen|=1;
        }
        if(rig){
            unsigned which{};CHECK(extract(text," origin=",&which,1)&&which>0);
            m.origin=w::Origin(which);
            CHECK(extract(text," pos=",m.position,3)&&extract(text," right=",m.axis[0],3)&&
                  extract(text," up=",m.axis[1],3)&&extract(text," forward=",m.axis[2],3));
            if(m.origin==w::Origin::relativeZeroTile)for(auto& x:m.position)x=float(x);
            float motion[4]{};
            if(extract(text," motion=",motion,4)&&motion[0]==1){
                m.hasMovement=true;std::memcpy(m.movement,motion+1,sizeof(m.movement));
            }
            e.seen|=2;
        }
        if(clip){
            float values[16]{};CHECK(extract(text," m=",values,16));
            std::memcpy(v.toPrevious.v,values,sizeof(values));e.seen|=4;
        }
    }
    CHECK(!std::fclose(log));
    md::Confirmed previous{};
    w::Origin previousOrigin{};
    ViewHistory history{};
    unsigned pairs=0,transfers=0,unmodified=0,priorAt=0,hasDelta=0;
    double worst=0.,maxShift=0.,maxDelta=0.;
    for(auto& [at,s]:frames){
        if(records&&(at<records->first||at>records->first+1))continue;
        if(!s.width||!s.eyes[0].seen)continue;
        CHECK(s.eyes[0].seen==7&&s.eyes[1].seen==7);
        bool ub=s.kind!=1;
        auto model=ub?lens::Model::unfinishedBusiness:lens::Model::rogueCity;
        CHECK(s.format==DXGI_FORMAT_R10G10B10A2_UNORM);
        const amd::Config cfg{{2112,2376},{s.width,s.height},DXGI_FORMAT_R10G10B10A2_UNORM,true,true,false};
        auto& a=s.eyes[0].view;
        md::Evidence input{};
        input.sceneFrame=a.frame;
        auto& tag=input.stamps[0];tag={s.gen,s.source};input.stamps[1]=tag;
        pass::Frame frame{s.dev,s.chain,s.gen,s.source,at};
        pass::Selection p{};
        p.scene={s.depth,s.mv,s.rgb,s.x,s.width,s.height,s.tw,s.th,
                 ub?trace::Layout::separateVelocity:trace::Layout::sixTargets};
        p.queue=23;
        p.z={frame,1,s.depth,3,16,96};
        p.mv={frame,2,s.mv,4,4,ub?8u:64u};
        p.rgb={frame,3,s.rgb,5,4,ub?64u:192u};
        w::Sample measured[2]{};
        lens::Frame seed{};
        if(records){
            unsigned k=at-records->first;
            CHECK(records->reads[k]==7&&records->resource[k]==s.display);
            seed.pair=records->poses[k];
            std::printf("Matched f=%u ue=%u serial=%u source=%u fullSeq=%u, post record/signal/save complete\n",
                        at,a.frame,s.display,s.source,seed.pair.seq);
        }else{
            seed.pair.seq=seq+at;seed.pair.predicted=sampleTime+at*13888889LL;
            seed.pair.head={0,0,0,0,0,0,true};
        }
        seed.renderedSeq=seed.pair.seq;
        rcvr::fg::Atlas atlas{};
        for(auto& id:atlas.stamps)id=tag;
        atlas.color.desc.Width=cfg.display.width*2;atlas.color.desc.Height=cfg.display.height;
        atlas.color.desc.Format=cfg.colorFormat;
        atlas.depth.desc.Width=atlas.velocity.desc.Width=s.tw;
        atlas.depth.desc.Height=atlas.velocity.desc.Height=s.th;
        for(unsigned eye=0;eye<2;++eye){
            auto& e=s.eyes[eye];auto& v=e.view;auto& m=e.world;
            v.region={eye*s.x,0,s.width,s.height};
            auto& r=atlas.regions[eye];r.x=v.region.x;r.width=s.width;r.height=s.height;
            v.projection=v.projectionNoAA;
            for(unsigned k=0;k<2;++k){
                v.jitter[k]=v.jitterPx[k]*(k?-2.f:2.f)/float(k?s.height:s.width);
                v.projection.v[2][k]+=v.jitter[k];
            }
            v.toPreviousAA=v.toPrevious;
            auto& b=v.toPreviousAA.v;
            for(unsigned k=0;k<4;++k)b[3][k]-=v.jitter[0]*b[0][k]+v.jitter[1]*b[1][k];
            for(unsigned j=0;j<4;++j)for(unsigned k=0;k<2;++k)b[j][k]+=v.jitter[k+2]*b[j][3];
            input.eyes[eye]=v;input.poseSequence[eye]=seed.renderedSeq;
            if(!records){
                seed.pair.camera[eye]={0,eye?3.2:-3.2,0,0,0,0,true};
                seed.pair.crop[eye]={0,FamilyOptics::topGuard,1,1};
                seed.pair.eyes[eye].type=XR_TYPE_VIEW;
                seed.pair.eyes[eye].pose=host::xrPose({{eye?.032:-.032,0,0},{}});
            }
            measured[eye]=m;measured[eye].observation=v;
        }
        auto full=seed.renderedSeq;auto clock=seed.pair.predicted;
        history.entries[full&255]=seed.pair;
        md::CameraPair pair{};
        const uint64_t queues[]{p.queue,p.queue};
        CHECK(md::capturePair(p,frame,input.eyes,queues,3,false,pair));
        CHECK(resolveVendorPose(history,clock,full,pair,measured,p,cfg,model,seed)==PoseStatus::ok);
        history.submitted=clock;
        const bool adjacent=pairs&&priorAt+1==at;
        md::Confirmed corrected{},next{};
        if(adjacent){
            auto original=atlas;
            unmodified+=md::transfer(original,model,cfg,seed,input,&previous,next)==md::Status::ok;
            if(!ub){
                CHECK(refineVendorHistory(seed,input,previous,corrected));
                auto bad=seed;bad.world[0].x+=.125;
                md::Confirmed invalid{};CHECK(!refineVendorHistory(bad,input,previous,invalid));
            }else corrected=previous;
        }
        VendorPacket packet{};
        packet.camera=seed;packet.evidence=input;packet.atlas=atlas;packet.origin=measured[0].origin;
        CHECK(measured[0].hasMovement==measured[1].hasMovement);
        packet.hasMovement=measured[0].hasMovement;
        if(packet.hasMovement){
            for(unsigned k=0;k<2;++k)std::memcpy(packet.movement[k],measured[k].movement,sizeof(packet.movement[k]));
            if(adjacent&&!ub){
                auto broken=packet;broken.movement[1][1]+=.0001f;
                CHECK(transferVendorPacket(broken,model,cfg,&previous,previousOrigin,next)==md::Status::badHistory);
                CHECK(!next.frame.stamp.source&&!broken.atlas.cameraStamp[0].source&&!broken.atlas.cameraStamp[1].source);
            }
        }
        auto code=transferVendorPacket(packet,model,cfg,adjacent?&previous:nullptr,previousOrigin,next);
        atlas=packet.atlas;previousOrigin=packet.origin;
        if(code!=md::Status::ok)std::fprintf(stderr,"transfer f=%u status=%u proj=%f,%f\n",at,unsigned(code),a.projectionNoAA.v[0][0],a.projectionNoAA.v[1][1]);
        CHECK(code==md::Status::ok);
        if(adjacent){
            auto test=atlas;test.cut=false;
            auto independent=corrected;
            if(!ub&&packet.hasMovement)CHECK(refineVendorHistory(seed,input,previous,independent,packet.movement));
            if(records)records->compare(independent.frame,next.frame);
            CHECK(lens::apply(test,model,cfg,next.frame,&independent.frame)==lens::Status::ok);
            for(unsigned i=0;i<2;++i){
                auto& raw=previous.frame.world[i];auto& adjusted=corrected.frame.world[i];
                maxShift=std::max(maxShift,length(Vec3{raw.x-adjusted.x,raw.y-adjusted.y,raw.z-adjusted.z}));
                auto& m=s.eyes[i].world;
                if(m.hasMovement){
                    ++hasDelta;
                    auto& pos=seed.world[i];auto& delta=m.movement;
                    auto difference=Vec3{pos.x-adjusted.x-delta[0],pos.y-adjusted.y-delta[1],pos.z-adjusted.z-delta[2]};
                    maxDelta=std::max(maxDelta,length(difference));
                }
                for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)
                    worst=std::max(worst,std::abs(double(test.cameras[i].clipToPrevious[j][k])-input.eyes[i].toPrevious.v[j][k]));
            }
            ++transfers;
        }
        ++pairs;priorAt=at;previous=next;
    }
    std::printf("Replay: %u logged stereo pairs, %u adjacent passed (%u uncorrected), max shift %.9g cm, max clip error %.9g, delta %u/%.9g cm\n",
                pairs,transfers,unmodified,maxShift,worst,hasDelta,maxDelta);
    CHECK(pairs>=2&&transfers);
    if(records){
        CHECK(pairs==2&&transfers==1);
        auto interval=records->poses[1].predicted-records->poses[0].predicted;
        const char* decision=interval<13888889LL*3/2?"skip (under 1.5 periods)":
                             interval>55000000LL?"reset (over 55 ms)":"eligible timing only";
        std::printf("Host interval policy at 72 Hz: %s\n",decision);
        std::printf("SYNC PASS fullSeq gap=%u predicted gap %.3f ms. Traced UE data, post marker and host poses. "
                    "Fixtures: queue/list tickets, callback now=prediction, Family crop rule, centered reversed infinite "
                    "projection terms, reconstructed AA companion. No GPU/XR timing measurement.\n",
                    records->sequence[1]-records->sequence[0],double(interval)*1.e-6);
    }else std::puts("Unpaired trace replay: XR history and identifiers are synthetic fixtures.");
}
