#include "family.hpp"
#include <cstdlib>

namespace {
using namespace rcvr;
using namespace rcvr::fg;
using namespace rcvr::fg::optics;
using Frame = rcvr::fg::optics::Frame;
#define CHECK(v) do { if (!(v)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#v); std::exit(1); } } while (0)
constexpr amd::Config full{{2112,2304},{1664,1792},DXGI_FORMAT_R8G8B8A8_UNORM,true,true,false};
bool close(double x,double y,double eps=2e-6) { return std::abs(x-y)<eps; }

Frame shot(uint32_t source,Model model,RigCamera rendered) {
    RigInput raw{};
    raw.predictedNs=raw.controllerNs=12000000LL*source;
    Pose h{{31,22,157},detail::spin({0,0,1},.5)*detail::spin({1,0,0},-.18)};
    raw.head={toXR(h),true};
    XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    for (int i=0;i!=2;++i) {
        const auto p=compose(raw.head.pose,{{i?.033:-.033,0,0},{}});
        raw.eyes[i]={{p,true},{-.9,.79,.82,-.74},raw.predictedNs};
        views[i].pose=host::xrPose(p);
        views[i].fov={-.9f,.79f,.82f,-.74f}; // deliberately not the UE lens
    }
    RigOrigin origin{yawAnchor({8,13,121},-5),true};
    auto rig=buildRig(raw,origin,full.display.width,full.display.height);
    CHECK(rig.valid && host::FamilyOptics::prepare(model,raw,rig,views));
    host::ViewHistory history{};
    const auto seq=260u+source*3; // actual XR sample numbers need not be consecutive
    history.save(seq,rig,views);
    Frame f{};
    f.pair=history.entries[seq&255];
    f.renderedSeq=seq;
    f.stamp={9,source};
    f.nearCm=5;
    f.farCm=5000;
    f.jitterPx[0][0]=.25f; f.jitterPx[0][1]=-.125f;
    f.jitterPx[1][0]=-.25f; f.jitterPx[1][1]=.125f;
    CHECK(setRenderedHead(f,rendered));
    return f;
}
Atlas atlas(Stamp stamp) {
    Atlas a{};
    for (auto& s:a.stamps) s=stamp;
    a.color.desc.Width=2*full.display.width;
    a.color.desc.Height=full.display.height;
    for (unsigned i=0;i!=2;++i) {
        auto& r=a.regions[i];
        r.width=full.render.width; r.height=full.render.height; r.x=i*r.width;
        r.encoding=Encoding::sparseZero; r.scale[0]=r.scale[1]=1;
    }
    return a;
}
using Point=std::array<double,4>;
Point transform(Point p,const float (&m)[4][4]) {
    Point out{};
    for (int i=0;i!=4;++i) for (int j=0;j!=4;++j) out[j]+=p[i]*m[i][j];
    return out;
}
Point divide(Point p) {
    CHECK(p[3]>0);
    const double w=p[3];
    for (auto& a:p) a/=w;
    return p;
}
void matches(Point a,Point b,double eps=2e-6) {
    for (int i=0;i!=4;++i) CHECK(close(a[i],b[i],eps));
}
constexpr RigCamera zero{0,0,0,0,0,0,true};
void projection(Model model,bool infinite) {
    auto cfg=full;
    cfg.infiniteFar=infinite;
    Frame f=shot(1,model,zero);
    // Different display crops must recover the same full projection.
    f.pair.crop[0]={.06,.08,.92,.97};
    f.pair.crop[1]={.04,.04,.96,.93};
    auto a=atlas(f.stamp);
    CHECK(apply(a,model,cfg,f,nullptr)==Status::ok);
    CHECK(a.cut && a.unitsToMeters==.01f);
    CHECK(!a.verifiedMotion && !a.hudless && !a.deltaMs); // no invented producer metadata
    const auto tx=model==Model::rogueCity ? std::tan(detail::radians(50.)) : 1.;
    const auto ty=model==Model::rogueCity ? tx*.75 :
                  model==Model::unfinishedFixedY ? 1.125 : 2304./2112.;
    for (int i=0; i!=2; ++i) {
        auto& c=a.cameras[i];
        CHECK(a.stamps[0].matches(a.cameraStamp[i]));
        CHECK(close(c.position[0],0) && close(c.position[1],i?3.2:-3.2) && close(c.position[2],0));
        CHECK(close(c.up[2],1) && close(c.right[1],1) && close(c.forward[0],1));
        CHECK(c.jitter[0]==f.jitterPx[i][0] && c.jitter[1]==f.jitterPx[i][1]);
        CHECK(c.nearPlane==5 && c.farPlane==5000);
        CHECK(close(c.fovRadians,2*std::atan(ty)) && close(c.aspect,tx/ty));
        CHECK(!c.pinhole[0] && !c.pinhole[1]);
        auto corner=divide(transform({tx*5,ty*5,5,1},c.viewToClip));
        matches(corner,{1,1,1,1});
        auto depth=divide(transform({0,0,5000,1},c.viewToClip));
        matches(depth,{0,0,infinite?.001:0.,1});
        matches(divide(transform(corner,c.clipToView)),{5*tx,5*ty,5,1});
        matches(transform(corner,c.clipToPrevious),corner);
        matches(transform(corner,c.previousToClip),corner);
        CHECK(!std::memcmp(a.regions[i].clipToPrevious,c.clipToPrevious,sizeof(c.clipToPrevious)));
    }
}
void lateralMotion() {
    const auto model=Model::unfinishedBusiness;
    auto prev=shot(1,model,zero);
    auto now=shot(2,model,{0,10,5,0,0,0,true});
    auto a=atlas(now.stamp);
    CHECK(apply(a,model,full,now,&prev)==Status::ok && !a.cut);
    for (int i=0; i!=2; ++i) {
        const Point current={0,0,.05,1}; // 100 cm forward
        const auto& c=a.cameras[i];
        const auto projected=divide(transform(current,a.regions[i].clipToPrevious));
        matches(projected,{.1,.05*2112./2304.,.05,1});
        // prepare.hpp maps +NDC Y to negative screen pixels.
        CHECK(close(projected[0]*.5*full.render.width,83.2,1e-4));
        CHECK(close(-projected[1]*.5*full.render.height,-41.0666666667,1e-4));
        matches(divide(transform(projected,c.previousToClip)),current);
        matches(transform({0,0,0,1},c.clipToPrevious),{0,0,0,1}); // sky at infinity
    }
    // Changing only the jitter metadata must leave both matrices intact.
    auto b=atlas(now.stamp);
    now.jitterPx[0][1]=.49f; prev.jitterPx[0][1]=-.49f;
    CHECK(apply(b,model,full,now,&prev)==Status::ok);
    CHECK(!std::memcmp(a.regions,b.regions,sizeof(a.regions)));
    CHECK(!std::memcmp(a.cameras[0].viewToClip,b.cameras[0].viewToClip,sizeof(a.cameras[0].viewToClip)));
    CHECK(b.cameras[0].jitter[1]==.49f);
}

// Independent trigonometric projection from UE world to NDC, including the
// finite reversed depth branch and the signed yaw seam.
Point reference(Vec3 point, const RigCamera& c, const Frame& frame) {
    const auto dp=point-Vec3{c.x,c.y,c.z};
    const auto pitch=detail::radians(c.pitch),yaw=detail::radians(c.yaw),roll=detail::radians(c.roll);
    const double cp=std::cos(pitch),sp=std::sin(pitch),cr=std::cos(roll),sr=std::sin(roll);
    const double cy=std::cos(yaw),sy=std::sin(yaw);
    const auto u=dot(dp,{cy*sp*sr-sy*cr, sy*sp*sr+cy*cr,-cp*sr});
    const auto v=dot(dp,{-cy*sp*cr-sy*sr,-sy*sp*cr+cy*sr,cp*cr});
    const auto w=dot(dp,{cy*cp,sy*cp,sp});
    const double n=frame.nearCm,z=frame.farCm;
    return {u/w, v/w/1.125, n*(z-w)/(w*(z-n)), 1.};
}
void movingHead() {
    auto cfg=full;
    cfg.infiniteFar=false;
    const auto model=Model::unfinishedFixedY;
    auto prev=shot(70,model,{2e6,-4e6,240,5,179,-3,true});
    auto now=shot(71,model,{2e6-3,-4e6+4,241,10,-165,13,true});
    prev.nearCm=3.f; prev.farCm=28000.f;
    auto a=atlas(now.stamp);
    CHECK(apply(a,model,cfg,now,&prev)==Status::ok && !a.cut);
    for (int i=0; i!=2; ++i) {
        const auto& c=a.cameras[i];
        for (const Vec3 p: {Vec3{2e6-78,-4e6-9,261}, Vec3{2e6-900,-4e6+18,332}}) {
            const auto curr=reference(p,now.world[i],now);
            const auto prior=reference(p,prev.world[i],prev);
            matches(divide(transform(curr,c.clipToPrevious)),prior);
            matches(divide(transform(prior,c.previousToClip)),curr);
        }
    }
    CHECK(std::memcmp(a.regions[0].clipToPrevious,a.regions[1].clipToPrevious,sizeof(a.regions[0].clipToPrevious)));
    a.cut=true;
    CHECK(apply(a,model,cfg,now,&prev)==Status::ok && a.cut);
    const Point p{.3,.5,.04,1};
    for (auto& c:a.cameras) matches(transform(p,c.clipToPrevious),p);
}
void rejects() {
    const auto model=Model::rogueCity;
    const auto prev=shot(20,model,zero), now=shot(21,model,zero);
    auto reject=[&](auto mutate,Status expected) {
        Frame f=now;
        auto a=atlas(f.stamp);
        CHECK(apply(a,model,full,f,&prev)==Status::ok);
        mutate(f);
        CHECK(apply(a,model,full,f,&prev)==expected);
        CHECK(!a.cameraStamp[0].source && !a.cameraStamp[1].source);
    };
    reject([](Frame& f){f.stamp.source++;},Status::badSource);
    reject([](Frame& f){f.renderedSeq+=256;},Status::badSource);
    reject([](Frame& f){f.pair.predicted=0;},Status::badSource);
    reject([](Frame& f){f.world[1]={};},Status::badPose);
    reject([](Frame& f){f.world[0].roll=unknown;},Status::badPose);
    reject([](Frame& f){f.pair.camera[0].valid=false;},Status::badPose);
    reject([](Frame& f){std::swap(f.world[0],f.world[1]);},Status::badPose);
    reject([](Frame& f){f.nearCm=0;},Status::badLens);
    reject([](Frame& f){f.farCm=f.nearCm;},Status::badLens);
    reject([](Frame& f){f.jitterPx[1][0]=Frame{}.jitterPx[1][0];},Status::badLens);
    reject([](Frame& f){f.jitterPx[0][1]=-2;},Status::badLens);
    reject([](Frame& f){f.pair.crop[1].v0=0;},Status::badLens);
    reject([](Frame& f){f.pair.crop[1].u1=unknown;},Status::badLens);
    auto a=atlas(now.stamp);
    auto bad=prev; bad.stamp.generation++;
    CHECK(apply(a,model,full,now,&bad)==Status::badHistory);
    bad=prev; bad.stamp.source--;
    CHECK(apply(a,model,full,now,&bad)==Status::badHistory);
    bad=prev; bad.pair.predicted=now.pair.predicted;
    CHECK(apply(a,model,full,now,&bad)==Status::badHistory);
    bad=prev; bad.pair.camera[1]={};
    CHECK(apply(a,model,full,now,&bad)==Status::badHistory);
    auto cfg=full; cfg.reversedZ=false;
    CHECK(apply(a,model,cfg,now,&prev)==Status::badConfig);
    a.stamps[2].source--;
    CHECK(apply(a,model,full,now,&prev)==Status::badSource);
    a=atlas(now.stamp); a.regions[0].height--;
    CHECK(apply(a,model,full,now,&prev)==Status::badConfig);
    Frame f=now;
    CHECK(!setRenderedHead(f,{}));
    CHECK(!f.world[0].valid && !f.world[1].valid);
    f.pair.camera[0].yaw+=5;
    CHECK(!setRenderedHead(f,zero));
}
}

int main() {
    for (const auto model : {Model::rogueCity, Model::unfinishedBusiness, Model::unfinishedFixedY})
        for (bool inf : {false,true}) projection(model,inf);
    lateralMotion();
    movingHead();
    rejects();
    std::puts("PASS Family UE cameras: RC/UB, reverse finite + infinite, stereo parallax, jitter, cuts, stale inputs. CPU only.");
}
