#include "../gesture.hpp"

#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
using namespace rcvr;
[[noreturn]] void stop(const char* expression,int line) {
    std::fprintf(stderr,"FAIL gestures at %d: %s\n",line,expression);
    std::exit(1);
}
#define REQUIRE(e) do {if (!(e)) stop(#e,__LINE__);} while(false)
bool close(Vec3 a,Vec3 b) {return length(a-b)<1.e-7;}
constexpr Vec3 shoulder{-15,21,-10};
constexpr Vec3 thigh{-5.20,24.025,-75.43};

struct Test {
    Rig rig;
    GestureState state;
    GestureZones zones;
    std::int64_t period;
    Vec3 eye{4,-8,0},hand{};
    Quat body;
    int shoulderCount=0, hipCount=0, openingCount=0;
    explicit Test(int hz=90,double yaw=0):period(std::llround(1.e9/hz)),body(yawAnchor({},yaw).q) {
        rig.valid=true;
        rig.predictedNs=64712892462LL;
        rig.head={eye.x,eye.y,eye.z,0,yaw,0,true};
        rig.grips[1].valid=true;
    }
    Vec3 world(Vec3 local) const {return eye+rotate(body,local);}
    Gestures tick(Vec3 p,double squeeze=0,double trigger=0,bool allowed=true) {
        hand=p;
        Vec3 w=world(p);
        rig.grips[1].x=w.x;
        rig.grips[1].y=w.y;
        rig.grips[1].z=w.z;
        rig.predictedNs+=period;
        auto g=stepGestures(state,rig,squeeze,trigger,allowed,zones);
        if (g.shoulderDraw) ++shoulderCount;
        if (g.hipDraw) ++hipCount;
        if (g.hipPressed) ++openingCount;
        REQUIRE(!(g.shoulderDraw && g.hipDraw));
        REQUIRE(g.hipAmount>=0 && g.hipAmount<=1);
        return g;
    }
    void move(Vec3 p,double squeeze=0,double trigger=0) {
        // Interpolate positions from test_shoulder.lua. Large instantaneous
        // teleports are invalid input to the native host.
        const Vec3 start=hand;
        for (int j=1;j<=6;++j) {
            const auto g=tick(start+(p-start)*(j/6.),squeeze,trigger);
            REQUIRE(g.valid && !g.shoulderDraw && !g.hipDraw);
        }
    }
};

int checkShoulder(int hz,double yaw) {
    Test t(hz,yaw);
    const auto first=t.tick(shoulder,1);
    REQUIRE(first.valid && first.shoulderNear && !first.shoulderDraw);
    REQUIRE(close(first.shoulder,t.world(shoulder)));
    const Vec3 good[]={shoulder,{-49,21,-10},{-15,55,-10},{-15,21,29},{-5,22,18},
                       {-20,7,0},{-4,12,16},{-4,26,0},{-25,28,-27}};
    for (auto p:good) {
        t.move({43,25,-10});
        t.move(p);
        auto g=t.tick(p,1);
        REQUIRE(g.shoulderNear && g.shoulderDraw && !g.hipNear);
        for (int i=0;i<hz;++i) REQUIRE(!t.tick(p,1).shoulderDraw);
        t.move({-15,59,-10});
        t.move(shoulder);
        REQUIRE(!t.tick(shoulder,.85).shoulderDraw);
    }
    const Vec3 bad[]={{0,7,1},{-1,12,16},{6,26,0},{5,12,10},{15,21,-10},{-15,-21,-10},{-15,1,-10},
                      {-15,21,-36},{-15,21,32},{-52,21,-10},{5,25,-85}};
    for (auto p:bad) {
        t.move({45,28,-12});
        t.move(p);
        const auto g=t.tick(p,1);
        REQUIRE(!g.shoulderNear && !g.shoulderDraw);
        t.move(shoulder,1); // no pre-grab through the threshold
        REQUIRE(!t.tick(shoulder,1).shoulderDraw);
    }
    REQUIRE(t.shoulderCount==9 && !t.hipCount && !t.openingCount);
    return t.shoulderCount;
}

void checkHolster(int hz,double yaw) {
    Test t(hz,yaw);
    auto g=t.tick(thigh);
    REQUIRE(g.hipNear && !g.hipOpen && !g.shoulderNear);
    REQUIRE(close(g.hipCenter,t.world(thigh)));
    g=t.tick(thigh,.95,.8);
    REQUIRE(g.hipPressed && g.hipOpen && g.triggerConsumed && !g.hipDraw);
    for (int i=0;i<hz;++i) {
        g=t.tick(thigh,.95,.8);
        REQUIRE(g.hipOpen && g.triggerConsumed && !g.hipPressed);
        if (g.hipDraw) REQUIRE(g.hipAmount>=.12);
    }
    REQUIRE(t.hipCount==1 && t.openingCount==1 && !t.shoulderCount);
    REQUIRE(std::abs(g.hipAmount-1)<1.e-8);
    REQUIRE(close(g.hipSlot,t.world({-.70,30.29,-73.93})));
    g=t.tick(thigh);
    REQUIRE(g.hipOpen && !g.triggerConsumed);
    g=t.tick(thigh,.91,.85);
    REQUIRE(!g.triggerConsumed && !g.hipPressed && !g.hipDraw); // second trigger passes through
    const Vec3 buffer=thigh+Vec3{23,0,0},far=thigh+Vec3{29,0,0};
    REQUIRE(t.tick(buffer).hipNear);
    REQUIRE(!t.tick(far).hipNear);
    REQUIRE(!t.tick(buffer).hipNear);
    for (int i=0;i<hz;++i) g=t.tick(far);
    REQUIRE(!g.hipOpen && g.hipAmount==0);
    REQUIRE(!t.tick(thigh).hipOpen);
    REQUIRE(t.tick(thigh,0,.8).hipPressed);
    REQUIRE(t.tick(far,0,.8).triggerConsumed); // keep consuming until release
    g=t.tick(thigh,0,.8);
    REQUIRE(g.triggerConsumed && !g.hipOpen && !g.hipPressed);
    REQUIRE(!t.tick(thigh).triggerConsumed);
    REQUIRE(!t.tick(thigh,1).hipDraw);
    for (int i=0;i<hz;++i) t.tick(thigh,1);
    for (int i=0;i<hz;++i) REQUIRE(!t.tick(thigh,1,.8).hipDraw);
    REQUIRE(t.tick(thigh).hipOpen);
    REQUIRE(t.tick(thigh,1).hipDraw);
    REQUIRE(t.hipCount==2 && t.openingCount==3);
}

void checkResets() {
    for (int why=0;why<8;++why) {
        Test t;
        REQUIRE(t.tick(shoulder).valid);
        if (why==0) t.rig.grips[1].valid=false;
        if (why==1) t.rig.head.valid=false;
        if (why==2) t.rig.valid=false;
        if (why==3) t.rig.predictedNs+=65000000;
        if (why==4) t.rig.predictedNs-=65000000;
        if (why==5) t.rig.head.x+=43;
        const auto g=t.tick(shoulder,why==6?std::numeric_limits<double>::quiet_NaN():1,0,why!=7);
        REQUIRE(!g.valid && !g.shoulderDraw && !g.hipDraw && !t.state.predictedNs);
        t.rig.grips[1].valid=t.rig.head.valid=t.rig.valid=true;
        t.rig.head.x=t.eye.x;
        REQUIRE(!t.tick(shoulder,1).shoulderDraw);
        REQUIRE(!t.tick(shoulder,.48).shoulderDraw);
        REQUIRE(!t.tick(shoulder,.31).shoulderDraw);
        REQUIRE(t.tick(shoulder,.85).shoulderDraw);
        REQUIRE(!stepGestures(t.state,t.rig,.85,0,true).shoulderDraw);
    }
    Test t;
    t.tick(thigh);
    REQUIRE(t.tick(thigh,1,.82).hipOpen);
    REQUIRE(!t.tick(thigh,1,.82,false).valid);
    for (int i=0;i<30;++i) {
        auto g=t.tick(thigh,1,.82);
        REQUIRE(!g.hipOpen && !g.hipDraw && !g.triggerConsumed);
    }
    t.tick(thigh);
    REQUIRE(!t.tick(shoulder,1).valid); // instant hand warp
    REQUIRE(!t.tick(shoulder,1).shoulderDraw);
    REQUIRE(!t.tick(shoulder).shoulderDraw);
    REQUIRE(t.tick(shoulder,1).shoulderDraw);
}

void checkBody() {
    Test t;
    t.tick(shoulder);
    t.rig.head.yaw=80;
    t.rig.head.pitch=-87;
    auto g=t.tick(shoulder,1);
    REQUIRE(g.shoulderDraw && g.bodyYawDeg==0);
    t.rig.head.pitch=0;
    g=t.tick(shoulder);
    REQUIRE(std::abs(g.bodyYawDeg-240./90)<1.e-6);
    t.zones.fixedYaw=true;
    t.zones.bodyYawDeg=0;
    t.rig.head.z-=12;
    t.move(thigh);
    g=t.tick(thigh);
    REQUIRE(g.hipNear && close(g.hipCenter,t.world(thigh)));
    t.zones.hipClosed.x+=6;
    REQUIRE(close(t.tick(thigh).hipCenter,t.world(thigh)+Vec3{6,0,0}));
}

void checkRawInput() {
    // End-to-end test from OpenXR metres. The initial local yaw is 90°.
    const Pose head=yawAnchor({81,15,168},90);
    RigInput src;
    src.predictedNs=src.controllerNs=812349008123LL;
    src.head={toXR(head),true};
    for (int i=0;i<2;++i) {
        Pose eye=compose(head,{{0,i?3.2:-3.2,0},{}});
        src.eyes[i]={{toXR(eye),true},{-.85,.85,.85,-.85},src.predictedNs};
    }
    src.grips[1]={toXR(compose(head,{shoulder,{}})),true};
    RigOrigin origin;
    GestureState state;
    auto run=[&](double grip,bool stale) {
        src.predictedNs+=11000000;
        src.controllerNs=src.predictedNs-(stale?1:0);
        for (auto& eye:src.eyes) eye.predictedNs=src.predictedNs;
        auto rig=buildRig(src,origin,960,1080);
        REQUIRE(rig.valid);
        return stepGestures(state,rig,grip,0,true);
    };
    REQUIRE(run(0,false).shoulderNear);
    REQUIRE(run(.9,false).shoulderDraw);
    REQUIRE(!run(.9,true).valid);
    REQUIRE(!run(.9,false).shoulderDraw);
}
} // namespace

int main() {
    const int rates[]={30,60,72,90,120,144};
    const double yaws[]={0,detail::degrees(.33),90,180,detail::degrees(-1.69)};
    int draws=0;
    for (int hz:rates) for (double yaw:yaws) {
        draws+=checkShoulder(hz,yaw);
        checkHolster(hz,yaw);
    }
    checkResets();
    checkBody();
    checkRawInput();
    std::printf("PASS gestures: %d shoulder draws, 30 hip cycles, stale/lost tracking, menu, jump, body yaw, rig\n",draws);
}
