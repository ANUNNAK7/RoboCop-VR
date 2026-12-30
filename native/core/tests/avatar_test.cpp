#include "../avatar.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
using namespace rcvr;
[[noreturn]] void stop(const char* expression,int line) {
    std::fprintf(stderr,"FAIL avatar at line %d: %s\n",line,expression);
    std::exit(1);
}
#define REQUIRE(e) do {if (!(e)) stop(#e,__LINE__);} while(false)
bool close(double a,double b) {return std::abs(a-b)<1.e-6;}
bool close(Vec3 a,Vec3 b) {return length(a-b)<1.e-6;}
bool same(Pose a,Pose b) {return close(a.p,b.p) && close(std::abs(dot(a.q,b.q)),1);}

// Procedural reference only. No asset, player data or recorded pose is needed.
AvatarBind fixture(double angle=0) {
    const auto mesh=yawAnchor({2,-3,1},angle);
    auto joint=[&](double x,double y,double z){return compose(mesh,{{x,y,z},{}});};
    AvatarBind b;
    b.head=joint(0,0,168).p;
    for (int i=0;i<2;++i) {
        const double s=i?1:-1;
        auto& a=b.arms[i];
        a.upper=joint(-2,20*s,152);
        a.lower=joint(24,20*s,152);
        a.hand=joint(53,20*s,152);
        a.cuff=joint(38,20*s+1,151);
        a.finger=joint(60,20*s,152).p;
        a.edge={0,0,5};
        a.hasFinger=a.hasCuff=true;
        b.legs[i]={joint(0,10*s,100),joint(8,10*s,54),joint(0,10*s,8),true};
        b.feet[i]=b.legs[i].foot.p;
    }
    for (int i=0;i<3;++i) {
        b.spine[i]=joint(0,0,110+15*i);
        b.hasSpine[i]=true;
    }
    b.hipClosed=joint(4,17,100).p;
    b.hipTravel=rotate(mesh.q,{9,13,3});
    b.hasHip=true;
    return b;
}

Rig sample() {
    Rig r;
    r.valid=true;
    r.predictedNs=431201234567LL;
    r.head={0,0,0,0,0,0,true};
    r.grips[0]={27,-20,-34,0,0,0,true};
    r.grips[1]={27,20,-34,0,0,0,true};
    return r;
}
AvatarPose frame(AvatarState& state,const AvatarBind& bind,Rig& r,AvatarAnchor a,AvatarOptions o={}) {
    r.predictedNs+=11111111;
    return solveAvatar(state,bind,r,a,o);
}
void checkRestingPose() {
    const auto bind=fixture(90);
    const AvatarAnchor anchor{{},0,-178};
    AvatarState state;
    Rig r=sample();
    r.grips[0].valid=false;
    r.head.pitch=-80;
    auto visual=restingAvatarRig(r,bind,state,178);
    REQUIRE(visual.grips[0].valid && !r.grips[0].valid && r.grips[1].valid);
    REQUIRE(visual.grips[1].x==r.grips[1].x && visual.grips[1].pitch==r.grips[1].pitch);
    auto pose=frame(state,bind,visual,anchor);
    REQUIRE(pose.valid && pose.arms[0].hand.p.z<-57 && pose.arms[0].hand.p.y<-22);
    REQUIRE(close(pose.arms[1].hand.p,{23,20,-34}));
    r.predictedNs=visual.predictedNs;
    r.head.z=-12;
    r.grips[1].valid=false;
    visual=restingAvatarRig(r,bind,state,178);
    REQUIRE(!r.grips[1].valid && !r.grips[0].valid);
    const auto down=frame(state,bind,visual,anchor);
    REQUIRE(down.valid && same(pose.root,down.root) && down.arms[1].hand.p.y>22);
    REQUIRE(close(down.arms[0].hand.p.z,pose.arms[0].hand.p.z));
    r=sample();
    r.predictedNs=visual.predictedNs;
    const auto back=frame(state,bind,r,anchor);
    REQUIRE(back.valid && close(back.arms[0].hand.p,{23,-20,-34}));
}
void checkSpaces() {
    const double angles[]={-90,0,90,132};
    const double yaws[]={-175,-90,0,72,178};
    for (double angle:angles) for (double yaw:yaws) {
        const auto bind=fixture(angle);
        REQUIRE(validAvatarBind(bind));
        AvatarState state;
        Rig r=sample();
        const AvatarAnchor a{{4700,-2700,215},yaw,37};
        const Pose base=yawAnchor(a.cameraCm,yaw);
        const auto b=frame(state,bind,r,a);
        REQUIRE(b.valid && !b.moving && same(b.head,base));
        REQUIRE(b.predictedNs==r.predictedNs && close(b.yawDeg,yaw));
        REQUIRE(close(rotate(b.root.q,bind.head)+b.root.p,
                      a.cameraCm+rotate(base.q,{-13,0,-10})));
        REQUIRE(close(b.zones.hipClosed,{-9,17,-78}) && close(b.zones.hipTravel,{9,13,3}));
        for (int i=0;i<2;++i) {
            const double s=i?1:-1;
            auto& w=b.arms[i];
            auto& l=b.local[i];
            REQUIRE(w.valid && w.hasCuff && l.valid && l.rollTracked);
            REQUIRE(same(w.upper,compose(b.root,l.upper)));
            REQUIRE(same(w.lower,compose(b.root,l.lower)));
            REQUIRE(same(w.cuff,compose(b.root,l.cuff)));
            REQUIRE(same(w.hand,compose(b.root,l.hand)));
            REQUIRE(same(w.hand,compose(base,{{23,20*s,-34},{}})));
            REQUIRE(close(length(w.upper.p-w.lower.p),26));
            REQUIRE(close(length(w.lower.p-w.hand.p),29));
            REQUIRE(close(b.shoulder[i],a.cameraCm+rotate(base.q,{-15,21*s,-10})));
            REQUIRE(close(b.legs[i].foot.p.z,45));
        }
        // The channel may apply the anchor in Lua instead. The mesh-space
        // joints stay identical and only the component root needs composing.
        AvatarState host;
        const auto local=solveAvatar(host,bind,r,AvatarAnchor{{},0,-178});
        REQUIRE(local.valid && same(compose(base,local.root),b.root));
        for (int i=0;i<2;++i) {
            REQUIRE(same(local.local[i].hand,b.local[i].hand));
            REQUIRE(same(local.local[i].cuff,b.local[i].cuff));
        }
    }
}

void checkLeanAndSupport() {
    auto bind=fixture(90);
    AvatarState state;
    Rig r=sample();
    AvatarAnchor a{{0,0,178},0,0};
    const auto start=frame(state,bind,r,a);
    REQUIRE(start.valid);
    r.head.pitch=-85;r.head.yaw=135;
    AvatarPose b;
    for (int i=0;i<90;++i) b=frame(state,bind,r,a);
    REQUIRE(b.valid && close(b.yawDeg,0) && close(b.leanCm,11));
    REQUIRE(same(b.root,start.root));
    REQUIRE(close(b.zones.hipClosed,start.zones.hipClosed));
    REQUIRE(close(b.arms[0].upper.p-start.arms[0].upper.p,{-11,0,0}));
    REQUIRE(close(b.arms[1].hand.p,start.arms[1].hand.p));
    REQUIRE(close(b.spine[0].p-start.spine[0].p,{-2.2,0,0}));
    REQUIRE(close(b.spine[1].p-start.spine[1].p,{-6.6,0,0}));
    REQUIRE(close(b.spine[2].p-start.spine[2].p,{-11,0,0}));
    REQUIRE(close(b.legs[0].foot.p,start.legs[0].foot.p));
    AvatarOptions clearance;
    clearance.lookDownClearance=13;
    const auto visible=frame(state,bind,r,a,clearance);
    REQUIRE(visible.valid && same(visible.head,b.head));
    REQUIRE(close(visible.root.p-b.root.p,{-13,0,0}));
    REQUIRE(close(visible.zones.hipClosed-b.zones.hipClosed,{-13,0,0}));
    REQUIRE(close(visible.arms[1].hand.p,b.arms[1].hand.p));
    for (bool& v:bind.hasSpine) v=false;
    b=frame(state,bind,r,a);
    REQUIRE(b.valid && b.leanCm==0 && close(b.arms[0].upper.p,start.arms[0].upper.p));
    r.head.pitch=0;r.head.yaw=30;
    b=frame(state,bind,r,a);
    REQUIRE(b.valid && close(b.yawDeg,0));
    r.head.yaw=85;
    b=frame(state,bind,r,a);
    REQUIRE(b.valid && close(b.yawDeg,240./90));
    a.yawDeg=30;
    b=frame(state,bind,r,a);
    REQUIRE(b.valid && close(b.yawDeg,30+2*240./90));
    a.yawDeg=r.head.yaw=0;
    AvatarOptions opts;
    opts.generation=3;
    opts.supporting[0]=true;
    opts.supportPalm[0]=yawAnchor({40,-12,155},0);
    for (int i=0;i<20;++i) b=frame(state,bind,r,a,opts);
    REQUIRE(b.valid && close(b.local[0].brace,1) && close(b.local[1].brace,0));
    REQUIRE(close(b.arms[0].hand.p,{36,-12,155}));
    REQUIRE(b.local[0].hasTwist && b.local[0].hasCuff);
    REQUIRE(length(b.arms[0].cuff.p-b.arms[0].lower.p)>13);
    opts.supporting[0]=false;
    opts.generation=4;
    b=frame(state,bind,r,a,opts);
    REQUIRE(b.valid && !b.local[0].brace);
}

void checkWalking(bool trace) {
    const auto bind=fixture(90);
    AvatarState state;
    Rig r=sample();
    AvatarAnchor a{{0,0,178},0,0,{0,0,89},true};
    auto b=frame(state,bind,r,a);
    const Vec3 home=b.zones.hipClosed;
    REQUIRE(!b.moving);
    r.head.x=6;
    b=frame(state,bind,r,a);
    REQUIRE(!b.moving && close(b.zones.hipClosed,home)); // physical lean is not a step
    r.head.x=0;
    bool raised[2]{},tray=false;
    for (int j=0;j<240;++j) {
        const Vec3 d=j<90?Vec3{1.5,.4,0}:j<180?Vec3{-.55,-1.7,0}:Vec3{};
        a.pawn=a.pawn+d;
        a.cameraCm=a.cameraCm+d;
        b=frame(state,bind,r,a);
        REQUIRE(b.valid);
        if (j<180) REQUIRE(b.moving);
        if (length(b.zones.hipClosed-home)>1) tray=true;
        for (int i=0;i<2;++i) {
            const auto& leg=b.legs[i];
            REQUIRE(leg.valid && unitPose(leg.thigh) && unitPose(leg.calf) && unitPose(leg.foot));
            REQUIRE(leg.foot.p.z>=7.999 && leg.foot.p.z<24);
            REQUIRE(length(leg.foot.p-leg.calf.p)<51);
            if (leg.foot.p.z>12) raised[i]=true;
            REQUIRE(close(b.arms[i].hand.p,a.cameraCm+Vec3{23,i?20.:-20.,-34}));
        }
        if (trace) {
            const auto& g=state.walk;
            std::printf("%.17g %.17g %.17g %.17g ",g.phase,g.forward,g.side,g.lift);
            for (const auto& leg:b.localLegs) for (auto v:{leg.calf.p,leg.foot.p})
                std::printf("%.17g %.17g %.17g ",v.x,v.y,v.z);
            std::putchar('\n');
        }
    }
    REQUIRE(raised[0] && raised[1] && tray && !b.moving);
    REQUIRE(close(b.zones.hipClosed,home));
    a.pawn.x+=1;
    REQUIRE(frame(state,bind,r,a).moving);
    a.pawn.z+=35;
    REQUIRE(!frame(state,bind,r,a).moving);
    a.pawn.x+=15;
    REQUIRE(!frame(state,bind,r,a).moving);
}

void checkGesturesAndTracking() {
    auto bind=fixture(-90);
    Rig r=sample();
    AvatarAnchor a{{42,-33,178},-15,0};
    GestureState state;
    AvatarState body;
    auto run=[&](double grip,double trigger) {
        auto b=frame(body,bind,r,a);
        REQUIRE(b.valid);
        return stepGestures(state,r,grip,trigger,true,b.zones);
    };
    r.grips[1]={-15,21,-10,0,0,0,true};
    REQUIRE(run(0,0).shoulderNear);
    REQUIRE(run(1,0).shoulderDraw);
    r.grips[1]={-8,20,-38,0,0,0,true};
    REQUIRE(run(0,0).valid);
    r.grips[1]={-4.5,23.5,-76.5,0,0,0,true};
    REQUIRE(run(0,0).hipNear);
    REQUIRE(run(1,1).hipPressed);
    int n=0;
    for (int i=0;i<20;++i) n+=run(1,1).hipDraw;
    REQUIRE(n==1);
    bind.hasHip=false;
    auto noSlot=frame(body,bind,r,a);
    REQUIRE(noSlot.valid && close(noSlot.zones.hipClosed,GestureZones{}.hipClosed));
    a.floorZ+=4;
    auto raised=frame(body,bind,r,a);
    REQUIRE(raised.valid && close(raised.zones.hipClosed.z,noSlot.zones.hipClosed.z+4));
    REQUIRE(!solveAvatar(body,bind,r,a).valid); // duplicate timestamp
    r.grips[1].valid=false;
    REQUIRE(!frame(body,bind,r,a).valid && !body.predictedNs);
    r=sample();
    r.grips[1].roll=std::numeric_limits<double>::quiet_NaN();
    REQUIRE(!frame(body,bind,r,a).valid);
    r=sample();
    REQUIRE(frame(body,bind,r,a).valid);
    AvatarOptions opts;opts.active=false;
    REQUIRE(!frame(body,bind,r,a,opts).valid && !body.prior[0].valid);
    a.floorZ=400;
    REQUIRE(!frame(body,bind,r,a).valid);
    bind.arms[1].lower=bind.arms[1].hand;
    REQUIRE(!validAvatarBind(bind));
    REQUIRE(!validAvatarBind({}));
}

// Optional read-only check for the developer's local rest poses. Values
// enter through stdin. No bind-pose data is copied into the distribution.
bool read(Vec3& v) {return std::scanf("%lf%lf%lf",&v.x,&v.y,&v.z)==3;}
bool read(Pose& p) {
    return read(p.p) && std::scanf("%lf%lf%lf%lf",&p.q.x,&p.q.y,&p.q.z,&p.q.w)==4;
}
void checkInput() {
    AvatarBind b;
    int n=0;
    while (read(b.head)) {
        REQUIRE(read(b.feet[0]) && read(b.feet[1]));
        for (int i=0;i<2;++i) {
            auto& a=b.arms[i];
            REQUIRE(read(a.upper) && read(a.lower) && read(a.hand) && read(a.cuff));
            REQUIRE(read(a.finger) && read(a.edge));
            a.hasFinger=a.hasCuff=true;
        }
        REQUIRE(validAvatarBind(b));
        auto rig=sample();
        AvatarState state;
        AvatarAnchor anchor{{},0,-178};
        for (int i=0;i<100;++i) {
            const double s=std::sin(.1*i);
            rig.grips[0].roll=43*s;
            rig.grips[1].pitch=17*s;
            rig.grips[0].x=32+9*s;
            rig.grips[1].z=-20+9*s;
            auto x=frame(state,b,rig,anchor);
            REQUIRE(x.valid && x.arms[0].hasCuff && x.arms[1].hasCuff);
            for (int j=0;j<2;++j) {
                Pose palm;
                REQUIRE(detail::fromCamera(rig.grips[j],palm));
                REQUIRE(close(x.arms[j].hand.p,palm.p-rotate(palm.q,{4,0,0})));
                REQUIRE(x.local[j].rollTracked);
            }
        }
        ++n;
    }
    REQUIRE(n>0 && std::feof(stdin));
    std::printf("PASS avatar: %d supplied rigs x 100 frames\n",n);
}
void benchmark() {
    auto b=fixture(90);
    b.legs[0].valid=b.legs[1].valid=false;
    for (bool& v:b.hasSpine) v=false;
    b.hasHip=false;
    Rig r=sample();
    AvatarState state;
    const AvatarAnchor a{{},0,-178};
    double sum=0;
    const auto start=std::chrono::steady_clock::now();
    constexpr int n=200000;
    for (int i=0;i<n;++i) {
        r.grips[0].roll=i%100-50;
        r.grips[1].pitch=i%54-27;
        r.grips[1].x=30+.2*(i%60);
        const auto p=frame(state,b,r,a);
        REQUIRE(p.valid);
        sum+=p.arms[0].cuff.p.y+p.arms[1].lower.q.z+p.arms[1].hand.p.z;
    }
    const auto elapsed=std::chrono::steady_clock::now()-start;
    std::printf("solveAvatar x %d synthesized frames, %.3f us/frame, checksum %.4f\n",
                n,std::chrono::duration<double,std::micro>(elapsed).count()/n,sum);
}
} // namespace

int main(int argc,char** argv) {
    if (argc==2 && !std::strcmp(argv[1],"--bind")) {checkInput();return 0;}
    if (argc==2 && !std::strcmp(argv[1],"--gait")) {checkWalking(true);return 0;}
    checkSpaces();
    checkRestingPose();
    checkLeanAndSupport();
    checkWalking(false);
    checkGesturesAndTracking();
    std::puts("PASS avatar: mesh/world, chest, arm IK, cuffs, support, gait, shoulder, hip, reset");
    if (argc==2 && !std::strcmp(argv[1],"--bench")) benchmark();
}
