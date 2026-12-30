#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../../host/vendor_scene.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
using namespace host;
namespace f=familyPasses;
#define CHECK(b) do{if(!(b)){std::fprintf(stderr,"scene check failed: %d\n",__LINE__);std::exit(1);}}while(false)
void test(bool ub){
    using rcvr::trace::Layout;
    VendorScene s{};
    s.frame={1,3,7,901,36};
    s.coverage.frame=s.frame;
    auto& hits=s.coverage.counts;
    hits.depth[0]=hits.depth[1]=5000;hits.motion[0]=hits.motion[1]=600;
    hits.background[0]=hits.background[1]=4400;hits.differentDepth=225;
    s.coverage.reason=rcvr::fg::metadata::coverage::evaluate(s.coverage);
    auto& p=s.passes;
    p.scene=ub?f::Candidate{236,225,237,2112,2112,2376,4224,2376,Layout::separateVelocity}:
               f::Candidate{182,191,187,1412,1409,1585,2824,1588,Layout::sixTargets};
    const rcvr::amd::Config cfg{{2112,2376},{p.scene.width,p.scene.height},DXGI_FORMAT_R8G8B8A8_UNORM,true,true,false};
    p.queue=23;p.reset=true;
    p.z={s.frame,1,p.scene.depth,3,16,96};
    p.mv={s.frame,2,p.scene.motion,4,4,ub?8u:64u};
    p.rgb={s.frame,3,p.scene.color,5,4,ub?64u:192u};
    auto receipt=[](const f::Ticket& t){return f::Receipt{t,23,7,901,300,404,3,true,false};};
    s.z=receipt(p.z);s.mv=receipt(p.mv);s.rgb=receipt(p.rgb);
    s.verifiedMotion=true;s.deltaMs=16.f;
    s.pose.stamp={7,901};s.pose.renderedSeq=300;
    s.color.stamp=s.pose.stamp;s.color.sequence=300;s.color.sceneFrame=s.views.sceneFrame=404;
    s.color.eyes=3;s.color.hudless=true;
    s.color.image.desc.Width=4224;s.color.image.desc.Height=2376;
    s.color.image.desc.Format=cfg.colorFormat;s.color.image.state=D3D12_RESOURCE_STATE_COPY_SOURCE;
    for(unsigned i=0;i<2;++i){
        s.views.stamps[i]=s.pose.stamp;s.views.poseSequence[i]=300;
        auto& v=s.views.eyes[i];v.frame=404;v.region={p.scene.x*i,0,p.scene.width,p.scene.height};
        auto& m=v.projectionNoAA.v;
        m[0][0]=m[1][1]=m[2][3]=1;m[3][2]=.85f;
        v.projection=v.projectionNoAA;
        for(int k=0;k<4;++k)v.toPrevious.v[k][k]=1;
        v.toPreviousAA=v.toPrevious;
    }
    using namespace rcvr::fg::metadata;
    CameraPair capture{};
    uint64_t queues[2]={23,23};
    CHECK(!capturePair(p,s.frame,s.views.eyes,queues,1,false,capture));
    CHECK(!capturePair(p,s.frame,s.views.eyes,queues,3,true,capture));
    queues[0]=42;
    CHECK(!capturePair(p,s.frame,s.views.eyes,queues,3,false,capture));
    queues[0]=23;
    CHECK(capturePair(p,s.frame,s.views.eyes,queues,3,false,capture));
    CHECK(s.bindCameras(capture));
    auto failCamera=[&](auto change){
        auto bad=s;auto pair=capture;change(bad,pair);
        CHECK(!bad.bindCameras(pair)&&!bad.views.poseSequence[0]&&!bad.views.poseSequence[1]);
    };
    failCamera([](auto&,auto& c){++c.frame.at;});
    failCamera([](auto&,auto& c){++c.serial[2];});
    failCamera([](auto&,auto& c){++c.ticket[0];});
    failCamera([](auto&,auto& c){c.eyes[1].region.x=0;});
    failCamera([](auto&,auto& c){c.eyes[1].jitterPx[0]=.5f;});
    failCamera([](auto& b,auto&){b.pose.renderedSeq+=256;});
    failCamera([](auto& b,auto&){b.mv.poseSequence+=256;});
    failCamera([](auto& b,auto&){b.rgb.replayed=true;});
    failCamera([](auto& b,auto&){++b.color.sceneFrame;});
    rcvr::fg::Atlas a{};
    CHECK(s.assemble(cfg,a)==S_OK&&a.regions[1].x==p.scene.x&&a.cut&&a.hudless&&a.verifiedMotion);
    CHECK(a.regions[0].curve==rcvr::fg::Curve::ueSignedSquare&&a.regions[1].scale[0]==-.5f*p.scene.width);
    auto reject=[&](auto change,HRESULT expected=E_INVALIDARG){
        auto bad=s;change(bad);
        CHECK(bad.assemble(cfg,a)==expected&&!a.verifiedMotion&&!a.hudless&&!a.stamps[0].source);
    };
    reject([](auto& b){b.mv.eyes=1;});
    reject([](auto& b){b.coverage.frame.source--;});
    reject([](auto& b){b.coverage.counts.depth[1]=300;});
    reject([](auto& b){b.coverage.counts.differentDepth=0;});
    reject([](auto& b){b.z.replayed=true;});
    reject([](auto& b){b.rgb.queue++;});
    reject([](auto& b){b.mv.complete=false;},E_PENDING);
    reject([](auto& b){b.passes.scene.x++;});
    reject([](auto& b){b.views.eyes[1].frame++;});
    reject([](auto& b){b.views.poseSequence[1]-=256;});
    reject([](auto& b){b.color.image.desc.Format=DXGI_FORMAT_R11G11B10_FLOAT;});
    reject([](auto& b){b.color.stamp.source++;});
    reject([](auto& b){b.color.hudless=false;});
    reject([](auto& b){b.color.sceneFrame++;});
    reject([](auto& b){b.verifiedMotion=false;});
    std::printf("PASS %s, matching engine inputs, 15 invalid or late pairs and 12 camera mismatches blocked\n",ub?"UB":"RC");
}
}
int main(){test(false);test(true);}
