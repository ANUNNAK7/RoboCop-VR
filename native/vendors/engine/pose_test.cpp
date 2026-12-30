#include "../../host/common.hpp"
#include <d3d12.h>
#undef small
#include "../../host/vendor_planes.hpp"
#include "../metadata/dxil.hpp"
#include <cstdlib>
#include <map>
#include <sstream>

namespace {
using namespace rcvr;
using namespace host;
namespace md=rcvr::fg::metadata;
namespace w=md::world;
namespace pass=md::passes;
namespace lens=rcvr::fg::optics;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
struct Data {
    md::Matrix projection{},clean{},prev{},prevAA{};
    float jitter[4]{},origin[4]{},dims[4]{};
    md::Region region{};
    unsigned frame{},padding[3]{};
    md::Matrix inverse{},normal{};
    float axis[3][4]{};
    float high[4]{},low[4]{};
    float relative[4]{},tile[4]{},delta[4]{};
};
static_assert(sizeof(Data)==592);
w::Layout shader(HMODULE module,bool ub){
    auto* f=std::fopen(ub?"ub.dxil":"rc.dxil","rb");
    CHECK(f&&!std::fseek(f,0,SEEK_END));
    auto bytes=std::ftell(f);
    CHECK(bytes>0&&!std::fseek(f,0,SEEK_SET));
    std::vector<unsigned char> code(static_cast<size_t>(bytes));
    CHECK(std::fread(code.data(),1,code.size(),f)==code.size()&&!std::fclose(f));
    md::Layout view{};w::Layout l{};md::dxil::Report r{};
    CHECK(md::dxil::read(md::dxil::factory(module),code.data(),code.size(),D3D12_SHVER_PIXEL_SHADER,view,&r,&l));
    char text[1024]{};
    CHECK(w::format(l,text,sizeof(text)));
    std::puts(text);
    CHECK(l.count==(ub?10u:8u)&&l.bytes==sizeof(Data)&&!l.overflow&&r.nested==unsigned(ub));
    return l;
}
constexpr XrTime sampleTime=1'000'000'000,now=sampleTime+16'000'000;
constexpr unsigned seq=813;
void run(lens::Model model,const w::Layout& layout,bool infinite){
    const bool ub=model!=lens::Model::rogueCity;
    pass::Frame frame{1,3,7,901,36};
    pass::Selection p{};
    p.scene=ub?pass::Candidate{236,225,237,2112,2112,2376,4224,2376,trace::Layout::separateVelocity}:
               pass::Candidate{182,191,187,1412,1409,1585,2824,1588,trace::Layout::sixTargets};
    p.queue=23;p.reset=true;
    p.z={frame,1,p.scene.depth,3,16,96};
    p.mv={frame,2,p.scene.motion,4,4,ub?8u:64u};
    p.rgb={frame,3,p.scene.color,5,4,ub?64u:192u};
    const amd::Config cfg{{2112,2376},{p.scene.width,p.scene.height},DXGI_FORMAT_R8G8B8A8_UNORM,true,infinite,false};
    RigInput raw{};raw.predictedNs=raw.controllerNs=sampleTime;
    raw.head={toXR({{20,23,160},detail::spin({0,0,1},.47)*detail::spin({1,0,0},-.19)}),true};
    XrView eyes[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    for(unsigned i=0;i<2;++i){
        auto e=compose(raw.head.pose,{{i?.033:-.033,0,0},{}});
        raw.eyes[i]={{e,true},{-.9,.79,.82,-.74},sampleTime};
        eyes[i].pose=host::xrPose(e);eyes[i].fov={-.9f,.79f,.82f,-.74f};
    }
    RigOrigin anchor{yawAnchor({8,13,121},-5),true};
    auto rig=buildRig(raw,anchor,cfg.display.width,cfg.display.height);
    CHECK(rig.valid&&FamilyOptics::prepare(model,raw,rig,eyes));
    ViewHistory history{};history.save(seq,rig,eyes);
    lens::Frame expected{};
    expected.pair=history.entries[seq&255];expected.renderedSeq=seq;
    expected.stamp={frame.generation,frame.source};expected.nearCm=7.5f;expected.farCm=125000;
    for(auto& j:expected.jitterPx)j[0]=j[1]=0;
    CHECK(lens::setRenderedHead(expected,{16237.19,-12557.22,560.48,-38.7,175.3,19.5,true}));
    lens::math::View geometry[2]{};
    CHECK(lens::math::views(expected,model,cfg,geometry)==lens::Status::ok);
    md::View views[2]{};w::Sample measured[2]{};
    for(unsigned eye=0;eye<2;++eye){
        Data u{};
        u.frame=404;u.region={eye*p.scene.x,0,cfg.render.width,cfg.render.height};
        u.origin[0]=float(u.region.x);
        u.dims[0]=float(u.region.width);u.dims[1]=float(u.region.height);
        u.dims[2]=1.f/u.dims[0];u.dims[3]=1.f/u.dims[1];
        auto& geo=geometry[eye];
        for(unsigned i=0;i<4;++i){
            for(unsigned j=0;j<4;++j)u.clean.v[i][j]=float(geo.projection.m[i][j]);
            u.prev.v[i][i]=1;
        }
        u.projection=u.clean;u.prevAA=u.prev;
        u.jitter[0]=.5f*u.dims[2];u.jitter[1]=-.75f*u.dims[3];
        u.projection.v[2][0]=u.jitter[0];u.projection.v[2][1]=u.jitter[1];
        u.prevAA.v[3][0]=-u.jitter[0];u.prevAA.v[3][1]=-u.jitter[1];
        auto& b=geo.basis;
        const double position[]{b.p.x,b.p.y,b.p.z};
        for(unsigned j=0;j<3;++j){
            u.high[j]=float(position[j]);u.low[j]=ub?float(position[j]-u.high[j]):0.f;
            u.relative[j]=u.high[j];u.delta[j]=.5f+j;
            auto a=b.axis[j];
            u.axis[j][0]=float(a.x);u.axis[j][1]=float(a.y);u.axis[j][2]=float(a.z);
            for(unsigned k=0;k<3;++k)u.normal.v[j][k]=u.inverse.v[j][k]=u.axis[j][k];
        }
        u.normal.v[3][3]=u.inverse.v[3][3]=1;
        CHECK(md::decode(layout.camera,&u,sizeof(u),u.region,views[eye]));
        CHECK(w::decode(layout,&u,sizeof(u),views[eye],measured[eye]));
        CHECK(measured[eye].origin==(ub?w::Origin::highLow:w::Origin::relativeZeroTile));
        CHECK(measured[eye].hasMovement&&measured[eye].movement[2]==2.5f);
        w::Sample tmp{};
        CHECK(!w::decode(layout,&u,sizeof(u)-1,views[eye],tmp));
        auto fail=[&](Data bad){CHECK(!w::decode(layout,&bad,sizeof(bad),views[eye],tmp)&&tmp.origin==w::Origin::invalid);};
        auto bad=u;bad.frame++;fail(bad);
        bad=u;bad.inverse.v[0][1]=.9f;fail(bad);
        bad=u;bad.high[0]=NAN;fail(bad);
        bad=u;bad.axis[2][1]=.25f;fail(bad);
        if(!ub){bad=u;bad.low[0]=1;fail(bad);}
        else{bad=u;bad.relative[0]+=1.f;fail(bad);}
        auto broken=layout;broken.fields[1].offset=broken.fields[0].offset;
        CHECK(!w::decode(broken,&u,sizeof(u),views[eye],tmp));
        broken=layout;broken.fields[1].offset=UINT16_MAX-3;
        CHECK(!w::decode(broken,&u,sizeof(u),views[eye],tmp));
    }
    md::CameraPair pair{};
    uint64_t queues[2]{23,23};
    CHECK(md::capturePair(p,frame,views,queues,3,false,pair));
    {
        namespace fc=rcvr::fg::metadata::final_color;
        auto display=cfg;display.colorFormat=DXGI_FORMAT_R10G10B10A2_UNORM;
        DirectVendorFrame bundle{};
        DirectVendorFrame::Copies input{p.z,p.mv,{frame,9,177,24,4224,2376,8},23,177,true,false,true,true};
        fc::Report report{frame,fc::Status::candidate,177,23,9,24,4224,2376,3,6,7,8,1,fc::Edge::draw,8,true};
        auto seal=[&](){return DirectVendorFrame::seal(11,p,pair,measured,input,report,14.f,false,bundle);};
        CHECK(seal()&&bundle.selection.queue==1);
        input.hudExcluded=false;CHECK(!seal()&&!bundle.session);input.hudExcluded=true;
        input.motion.index++;CHECK(!seal());input.motion=p.mv;
        input.replayed=true;CHECK(!seal());input.replayed=false;
        input.queue=4;CHECK(!seal());input.queue=23;
        input.postResource=178;CHECK(!seal());input.postResource=177;
        ++report.frame.at;CHECK(!seal());report.frame=frame;
        CHECK(seal());
        Direct stream{};rcvr::direct::FamilyTags tags{};
        stream.tags=&tags;stream.generation=tags.generation=7;stream.token=11;
        VendorScene joined{};
        auto bind=[&](){return bundle.join(stream,display,joined);};
        CHECK(bind()==E_PENDING&&!joined.color.sequence);
        tags.word[0]=rcvr::direct::familyTag(901,seq&255);
        tags.pose[0]=rcvr::direct::poseTag(896,seq);
        CHECK(bind()==E_PENDING);
        tags.pose[0]=rcvr::direct::poseTag(901,seq+1);
        CHECK(bind()==E_PENDING);
        tags.pose[0]=rcvr::direct::poseTag(901,seq);
        CHECK(bind()==S_OK&&joined.color.sequence==seq&&joined.color.sceneFrame==404);
        CHECK(resolveVendorPose(history,now,joined.color.sequence,bundle.cameras,bundle.world,joined.passes,
                                display,model,joined.pose)==PoseStatus::ok&&joined.bindCameras(bundle.cameras));
        tags.pose[0]=rcvr::direct::poseTag(901,seq+256);
        CHECK(bind()==S_OK&&resolveVendorPose(history,now,joined.color.sequence,bundle.cameras,bundle.world,
                               joined.passes,display,model,joined.pose)==PoseStatus::badHistory);
        stream.token++;CHECK(bind()==E_INVALIDARG&&!joined.color.sequence);
        stream.tags=nullptr;
    }
    lens::Frame output{};
    auto resolve=[&](unsigned sequence=seq,XrTime time=now){
        auto status=resolveVendorPose(history,time,sequence,pair,measured,p,cfg,model,output);
        if(status!=PoseStatus::ok)CHECK(!output.renderedSeq&&!output.stamp.source&&!output.world[0].valid&&!output.world[1].valid);
        return status;
    };
    CHECK(resolve()==PoseStatus::ok);
    CHECK(output.renderedSeq==seq&&output.stamp.matches(expected.stamp)&&output.pair.predicted==sampleTime);
    CHECK(md::equal(output.nearCm,expected.nearCm)&&md::equal(output.farCm,infinite?100000.f:expected.farCm));
    for(unsigned eye=0;eye<2;++eye){
        auto& a=expected.world[eye];auto& b=output.world[eye];
        CHECK(length(Vec3{a.x-b.x,a.y-b.y,a.z-b.z})<(ub?1.e-7:.002));
        CHECK(std::abs(a.pitch-b.pitch)<.00001&&std::abs(a.yaw-b.yaw)<.00001&&std::abs(a.roll-b.roll)<.00001);
        CHECK(md::equal(output.jitterPx[eye][0],.25f)&&md::equal(output.jitterPx[eye][1],.375f));
    }
    CHECK(resolve(seq&255)==PoseStatus::badHistory&&resolve(seq+256)==PoseStatus::badHistory);
    CHECK(resolve(seq,sampleTime-1)==PoseStatus::badHistory&&resolve(seq,sampleTime+ViewHistory::maxAge+1)==PoseStatus::badHistory);
    history.submitted=sampleTime;CHECK(resolve()==PoseStatus::badHistory);history.submitted=0;
    auto& h=history.entries[seq&255];
    auto tmp=h;h.eyes[0].pose.position.x+=.1f;CHECK(resolve()==PoseStatus::badTracking);h=tmp;
    std::swap(measured[0],measured[1]);CHECK(resolve()==PoseStatus::badWorld);std::swap(measured[0],measured[1]);
    auto old=measured[0];measured[0].position[0]+=5;CHECK(resolve()==PoseStatus::badStereo);measured[0]=old;
    ++pair.frame.source;CHECK(resolve()==PoseStatus::badScene);--pair.frame.source;
    auto& v=pair.eyes[0];v.projectionNoAA.v[0][0]=v.projection.v[0][0]=.3f;
    measured[0].observation=v;CHECK(resolve()==PoseStatus::badLens);
    std::printf("PASS model=%d infinite=%d fullSeq=%u frame=404 two eyes and invalid history/world/lens cases\n",
                int(model),int(infinite),seq);
}
#include "pose_replay.inl"
}
int wmain(int argc,wchar_t** argv){
    CHECK(argc>=2);
    {
        VendorPoseClock c{};XrDuration elapsed{};
        CHECK(!c.advance(0,100,elapsed)&&!c.advance(1,0,elapsed)&&!c.generation);
        CHECK(c.advance(12,100,elapsed)&&elapsed==0);
        CHECK(!c.advance(12,100,elapsed)&&!c.advance(12,99,elapsed)&&c.predicted==100);
        CHECK(!c.advance(13,-1,elapsed)&&c.generation==12&&c.predicted==100);
        CHECK(c.advance(12,150,elapsed)&&elapsed==50);
        CHECK(c.advance(13,80,elapsed)&&elapsed==0&&!c.advance(13,80,elapsed));
    }
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module);
    auto rc=shader(module,false),ub=shader(module,true);
    CHECK(FreeLibrary(module));
    for(auto model:{lens::Model::rogueCity,lens::Model::unfinishedBusiness,lens::Model::unfinishedFixedY})
        for(auto infinite:{false,true})run(model,model==lens::Model::rogueCity?rc:ub,infinite);
    if(argc>2&&!std::wcscmp(argv[2],L"--sync")){
        CHECK(argc==9);
        auto value=[](const wchar_t* s){
            wchar_t* end{};
            auto n=std::wcstoull(s,&end,10);CHECK(s!=end&&!*end&&n<=UINT32_MAX);
            return unsigned(n);
        };
        Recorded records{};
        records.first=value(argv[5]);records.sequence[0]=value(argv[6]);records.sequence[1]=value(argv[7]);
        records.firstSample=value(argv[8]);CHECK(records.firstSample<=1);
        records.load(argv[4]);
        replay(argv[3],&records);
    }else for(int i=2;i<argc;++i)replay(argv[i]);
    std::puts("PASS CPU only, no game or graphics device");
}
