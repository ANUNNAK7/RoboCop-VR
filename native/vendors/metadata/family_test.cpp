#include "family.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
namespace fg=rcvr::fg;
namespace md=fg::metadata;
namespace lens=fg::optics;
#define REQUIRE(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
struct Fixture {
    lens::Model model;
    rcvr::amd::Config cfg;
    unsigned rightX,zHeight;
    lens::Frame seed(unsigned id)const{
        rcvr::RigInput raw{};
        raw.predictedNs=raw.controllerNs=1000000000ll+id*27777778ll;
        raw.head={rcvr::toXR({{20,23,160},{}}),true};
        XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        for(int i=0;i!=2;++i){
            auto p=rcvr::compose(raw.head.pose,{{i?.032:-.032,0,0},{}});
            raw.eyes[i]={{p,true},{-.9,.79,.82,-.74},raw.predictedNs};
            views[i].pose=host::xrPose(p);
            views[i].fov={-.9f,.79f,.82f,-.74f};
        }
        rcvr::RigOrigin origin{rcvr::yawAnchor({8,13,121},-5),true};
        auto rig=rcvr::buildRig(raw,origin,cfg.display.width,cfg.display.height);
        REQUIRE(rig.valid&&host::FamilyOptics::prepare(model,raw,rig,views));
        host::ViewHistory history{};
        lens::Frame f{};
        f.renderedSeq=900+id*2;
        history.save(f.renderedSeq,rig,views);
        f.pair=history.entries[f.renderedSeq&255];
        f.stamp={9,id};f.nearCm=5;f.farCm=5000;
        REQUIRE(lens::setRenderedHead(f,{0,2.*id,5,0,.03*id,0,true}));
        return f; // jitter intentionally unknown
    }
    fg::Atlas atlas(fg::Stamp tag)const{
        fg::Atlas a{};
        for(auto& stamp:a.stamps)stamp=tag;
        a.color.desc.Width=cfg.display.width*2;a.color.desc.Height=cfg.display.height;
        a.depth.desc.Width=a.velocity.desc.Width=2*rightX;
        a.depth.desc.Height=a.velocity.desc.Height=zHeight;
        for(unsigned i=0;i!=2;++i){
            auto& r=a.regions[i];
            r.width=cfg.render.width;r.height=cfg.render.height;r.x=i*rightX;
            r.packedUE(fg::Curve::ueSignedSquare);
        }
        return a;
    }
    md::Evidence measure(lens::Frame seed,const md::Confirmed* prev)const{
        auto a=atlas(seed.stamp);
        for(unsigned i=0;i!=2;++i){
            seed.jitterPx[i][0]=i?.25f:-.25f;
            seed.jitterPx[i][1]=prev?.125f:-.375f;
        }
        REQUIRE(lens::apply(a,model,cfg,seed,prev?&prev->frame:nullptr)==lens::Status::ok);
        md::Evidence e{};
        e.sceneFrame=uint32_t(seed.stamp.source)+400;
        for(unsigned i=0;i!=2;++i){
            e.stamps[i]=seed.stamp;e.poseSequence[i]=seed.renderedSeq;
            auto& v=e.eyes[i];
            auto& c=a.cameras[i];
            v.region={i*rightX,0,cfg.render.width,cfg.render.height};
            v.frame=e.sceneFrame;
            std::memcpy(v.projectionNoAA.v,c.viewToClip,sizeof(v.projectionNoAA.v));
            std::memcpy(v.toPrevious.v,c.clipToPrevious,sizeof(v.toPrevious.v));
            v.projection=v.projectionNoAA;
            for(unsigned k=0;k!=2;++k){
                v.jitterPx[k]=seed.jitterPx[i][k];
                v.jitter[k]=v.jitterPx[k]*(k?-2.f:2.f)/float(k?v.region.height:v.region.width);
                v.projection.v[2][k]+=v.jitter[k];
                if(prev)v.jitter[k+2]=prev->eyes[i].jitter[k];
            }
            v.toPreviousAA=v.toPrevious;
            auto& b=v.toPreviousAA.v;
            for(int j=0;j<4;++j)b[3][j]-=v.jitter[0]*b[0][j]+v.jitter[1]*b[1][j];
            for(int j=0;j<4;++j)for(int k=0;k<2;++k)b[j][k]+=b[j][3]*v.jitter[k+2];
        }
        return e;
    }
    void run()const{
        auto first=seed(1),next=seed(2);
        auto a=atlas(first.stamp);
        auto ev=measure(first,nullptr);
        md::Confirmed before{},after{};
        REQUIRE(md::transfer(a,model,cfg,first,ev,nullptr,before)==md::Status::ok&&a.cut);
        a=atlas(next.stamp);ev=measure(next,&before);
        REQUIRE(md::transfer(a,model,cfg,next,ev,&before,after)==md::Status::ok&&!a.cut);
        REQUIRE(!a.verifiedMotion&&!a.hudless&&after.frame.stamp.matches(next.stamp));
        auto repeat=a;
        md::Confirmed duplicate{};
        REQUIRE(md::transfer(repeat,model,cfg,next,ev,&after,duplicate)==md::Status::badHistory);
        REQUIRE(!repeat.cameraStamp[0].source&&!repeat.cameraStamp[1].source&&!duplicate.frame.stamp.source);
        for(unsigned i=0;i!=2;++i){
            REQUIRE(a.cameraStamp[i].matches(next.stamp)&&after.frame.renderedSeq==next.pair.seq);
            REQUIRE(md::equal(after.frame.jitterPx[i][0],i?.25f:-.25f));
            REQUIRE(md::equal(a.cameras[i].jitter[1],.125f));
            REQUIRE(!std::memcmp(a.regions[i].clipToPrevious,ev.eyes[i].toPrevious.v,sizeof(md::Matrix)));
            REQUIRE(a.regions[i].valid(unsigned(a.depth.desc.Width),a.depth.desc.Height));
        }
        auto reject=[&](fg::Atlas bad,md::Evidence evidence){
            md::Confirmed out=after;
            REQUIRE(md::transfer(bad,model,cfg,next,evidence,&before,out)!=md::Status::ok);
            REQUIRE(!bad.cameraStamp[0].source&&!bad.cameraStamp[1].source&&!out.frame.stamp.source);
        };
        auto m=ev;m.poseSequence[1]-=256;reject(a,m);
        m=ev;++m.sceneFrame;reject(a,m);
        m=ev;++m.stamps[1].generation;reject(a,m);
        m=ev;m.eyes[1].jitterPx[0]=0;reject(a,m);
        m=ev;m.eyes[0].projection.v[0][0]+=1;m.eyes[0].projectionNoAA.v[0][0]+=1;reject(a,m);
        m=ev;m.eyes[1].toPrevious.v[3][0]+=.001f;m.eyes[1].toPreviousAA.v[3][0]+=.001f;reject(a,m);
        auto bad=a;bad.velocity.desc.Width--;reject(bad,ev);
        bad=a;bad.depth.desc.Width=bad.velocity.desc.Width=rightX+cfg.render.width-1;reject(bad,ev);
        bad=a;bad.color.desc.Width--;reject(bad,ev);
        bad=a;bad.regions[1].x--;reject(bad,ev);
        bad=a;bad.stamps[2].source--;reject(bad,ev);
        if(cfg.display.width!=cfg.render.width){
            m=ev;m.eyes[0].jitterPx[0]*=float(cfg.display.width)/float(cfg.render.width);reject(a,m);
            bad=a;bad.regions[1].x=cfg.display.width;reject(bad,ev);
        }
        // A dropped source cannot be treated as the previous render even
        // when the viewport, origin and low byte of its pose ID still match.
        auto skipped=before;--skipped.eyes[0].frame;
        REQUIRE(md::transfer(a,model,cfg,next,ev,&skipped,after)==md::Status::badHistory);
        a.cut=true;
        REQUIRE(md::transfer(a,model,cfg,next,ev,&skipped,after)==md::Status::ok&&a.cut);
        REQUIRE(a.cameras[0].clipToPrevious[3][0]==0.f);
        std::printf("PASS Family model=%u render=%ux%u rightX=%u color=%ux%u finite=%u, two eyes, continuity, mismatches and reset\n",
            unsigned(model),cfg.render.width,cfg.render.height,rightX,cfg.display.width*2,cfg.display.height,unsigned(!cfg.infiniteFar));
    }
};
}
int main(){
    for(auto model:{lens::Model::rogueCity,lens::Model::unfinishedBusiness,lens::Model::unfinishedFixedY})
        for(bool finite:{true,false}){
            const bool rc=model==lens::Model::rogueCity;
            Fixture f{model,{{2112,2376},{rc?1409u:2112u,rc?1585u:2376u},DXGI_FORMAT_R10G10B10A2_UNORM,true,!finite,false},
                rc?1412u:2112u,rc?1588u:2376u};
            f.run();
        }
}
