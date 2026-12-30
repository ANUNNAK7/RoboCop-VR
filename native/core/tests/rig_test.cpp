#include "../rig.hpp"

#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
using namespace rcvr;
using detail::radians;

[[noreturn]] void stop(const char* expression,int line) {
    std::fprintf(stderr,"FAIL stereo rig line %d: %s\n",line,expression);
    std::exit(1);
}
#define REQUIRE(e) do {if (!(e)) stop(#e,__LINE__);} while(false)
bool close(double a,double b) {return std::abs(a-b)<1.e-8;}
bool close(Vec3 a,Vec3 b) {return length(a-b)<1.e-8;}

Quat orientation(double pitch,double yaw,double roll) {
    return detail::spin({0,0,1},radians(yaw))*
           detail::spin({0,1,0},-radians(pitch))*
           detail::spin({1,0,0},-radians(roll));
}
Vec3 point(RigCamera c) {return {c.x,c.y,c.z};}

// Independently reconstruct Unreal's FRotator basis, including signs,
// to check camera rays after passing exactly six values to the bridge.
Vec3 rotateUE(RigCamera c,Vec3 v) {
    const double sp=std::sin(radians(c.pitch)), cp=std::cos(radians(c.pitch));
    const double sy=std::sin(radians(c.yaw)), cy=std::cos(radians(c.yaw));
    const double sr=std::sin(radians(c.roll)), cr=std::cos(radians(c.roll));
    const Vec3 forward{cp*cy,cp*sy,sp};
    const Vec3 right{sr*sp*cy-cr*sy,sr*sp*sy+cr*cy,-sr*cp};
    const Vec3 up{-cr*sp*cy-sr*sy,-cr*sp*sy+sr*cy,cr*cp};
    return forward*v.x+right*v.y+up*v.z;
}
void checkPose(RigCamera actual,Pose expected) {
    REQUIRE(actual.valid && close(point(actual),expected.p));
    const Vec3 axes[]={{1,0,0},{0,1,0},{0,0,1}};
    for (Vec3 a:axes) REQUIRE(close(rotateUE(actual,a),rotate(expected.q,a)));
}

int checkAngles() {
    int n=0;
    const double pitches[]={-120,-90,-89.999999999,-89.9999,-80,-35,0,46,87,89.9999,89.999999999,90,120};
    for (int yaw=-180;yaw<=180;yaw+=15) for (double pitch:pitches)
        for (int roll=-180;roll<=180;roll+=15) {
            const Pose p{{1,2,-3},orientation(pitch,yaw,roll)};
            checkPose(asRigCamera(p),p);
            ++n;
        }
    // Independent OpenXR rotations: looking upward, rightward and rolling.
    const double k=std::sqrt(.5);
    REQUIRE(close(asRigCamera(toUE({{},{k,0,0,k}})).pitch,90));
    REQUIRE(close(asRigCamera(toUE({{},{0,-k,0,k}})).yaw,90));
    REQUIRE(close(asRigCamera(toUE({{},{0,0,k,k}})).roll,-90));
    REQUIRE(!asRigCamera({{},{0,0,0,0}}).valid);
    return n;
}

RigInput sample(Pose head,std::int64_t time=781362891256LL) {
    RigInput s;
    s.predictedNs=s.controllerNs=time;
    s.head={toXR(head),true};
    for (int i=0;i<2;++i) {
        const double side=i?1:-1;
        const Pose eye{{.1*side,side*3.23,.05*side},orientation(.5*side,side*5.2,.7*side)};
        const Pose grip{{44,side*30,-27},orientation(40,0,0)};
        const Pose aim{{46,side*30,-28},orientation(2,side*14,side*2)};
        const Fov f=i?Fov{-.63,.92,.78,-.91}:Fov{-.98,.72,.84,-.74};
        s.eyes[i]={{toXR(compose(head,eye)),true},f,time};
        s.grips[i]={toXR(compose(head,grip)),true};
        s.aims[i]={toXR(compose(head,aim)),true};
    }
    return s;
}

int checkView(const RigInput& s,RigOrigin& origin,int width,int height,double margin) {
    const auto rig=buildRig(s,origin,width,height,{},margin);
    REQUIRE(rig.valid && rig.predictedNs==s.predictedNs);
    const double halfX=std::tan(radians(rig.fovDeg)*.5),halfY=halfX*height/width;
    double tightest=0;
    int rays=0;
    for (int i=0;i<2;++i) {
        const Pose eye=relative(origin.center,toUE(s.eyes[i].local.pose));
        checkPose(rig.eyes[i],eye);
        const auto uv=rig.uv[i];
        REQUIRE(uv.u0>=0 && uv.v0>=0 && uv.u1<=1 && uv.v1<=1);
        REQUIRE(uv.u1>uv.u0 && uv.v1>uv.v0);
        const auto f=s.eyes[i].fov;
        const double l=std::tan(f.left), r=std::tan(f.right);
        const double d=std::tan(f.down), u=std::tan(f.up);
        for (int x=0;x<=16;++x) for (int y=0;y<=16;++y) {
            const double a=x/16.,b=y/16.;
            const double texX=uv.u0+(uv.u1-uv.u0)*a,texY=uv.v0+(uv.v1-uv.v0)*b;
            const Vec3 requested{1,l+(r-l)*a,u+(d-u)*b};
            const Vec3 captured{1,(2*texX-1)*halfX,(1-2*texY)*halfY};
            const Vec3 actual=rotateUE(rig.eyes[i],captured);
            REQUIRE(close(actual,rotate(eye.q,requested)));
            const double sx=std::abs(2*texX-1),sy=std::abs(2*texY-1);
            if (sx>tightest) tightest=sx;
            if (sy>tightest) tightest=sy;
            ++rays;
        }
    }
    REQUIRE(close(tightest,1/margin));
    return rays;
}

int checkPair() {
    const Pose start{{54,-27,166},orientation(27,74,-19)};
    auto a=sample(start);
    RigOrigin origin;
    auto rig=buildRig(a,origin,960,1080);
    REQUIRE(rig.valid && origin.valid);
    REQUIRE(close(point(rig.head),{}) && close(rig.head.yaw,0));
    REQUIRE(close(rig.head.pitch,27) && close(rig.head.roll,-19));
    REQUIRE(close(origin.center.p,start.p));
    for (int i=0;i<2;++i) {
        const double sign=i?1:-1;
        const Pose head=relative(yawAnchor(start.p,74),start);
        checkPose(rig.eyes[i],compose(head,{{sign*.1,sign*3.23,sign*.05},orientation(.5*sign,5.2*sign,.7*sign)}));
        checkPose(rig.grips[i],compose(head,{{44,30*sign,-27},{}}));
        checkPose(rig.aims[i],compose(head,{{46,30*sign,-28},orientation(2,14*sign,2*sign)}));
    }
    const Pose moved=compose(yawAnchor(start.p,74),{{-4,17,-8},orientation(-28,132,22)});
    const auto b=sample(moved,a.predictedNs+11111111);
    rig=buildRig(b,origin,1080,1080,{-25,10});
    REQUIRE(rig.valid && close(point(rig.head),{-4,17,-8}));
    REQUIRE(close(rig.head.pitch,-28) && close(rig.head.yaw,132) && close(rig.head.roll,22));
    for (int i=0;i<2;++i) {
        const double sign=i?1:-1;
        auto raw=relative(origin.center,toUE(b.grips[i].pose));
        raw.q=raw.q*orientation(-25,0,-10*sign);
        checkPose(rig.grips[i],raw);
        checkPose(rig.aims[i],relative(origin.center,toUE(b.aims[i].pose)));
    }
    int rays=0;
    rays+=checkView(a,origin,960,1080,1.03);
    rays+=checkView(b,origin,1440,810,1);
    rays+=checkView(b,origin,1060,1060,1.08);
    rays+=checkView(sample({{100,77,-1},orientation(-90,48,-12)}),origin,870,1553,1.04);
    origin={};
    rig=buildRig(b,origin,1024,1024);
    REQUIRE(rig.valid && close(point(rig.head),{}) && close(rig.head.yaw,0));
    for (auto& eye:a.eyes) eye.fov={-radians(45),radians(45),radians(45),-radians(45)};
    rig=buildRig(a,origin,1024,1024,{},1);
    REQUIRE(close(rig.fovDeg,90) && close(rig.uv[0].u0,0) && close(rig.uv[1].v1,1));
    rig=buildRig(a,origin,2048,1024,{},1);
    REQUIRE(close(rig.fovDeg,2*detail::degrees(std::atan(2))));
    REQUIRE(close(rig.uv[0].u0,.25) && close(rig.uv[0].u1,.75));
    return rays;
}

void checkSteadyGrips(){
    const Pose start{{0,0,166},{}};
    for(int hz:{72,90,120}){
        GripStabilizer stable;
        std::int64_t ns=670000000000LL;
        const auto period=std::int64_t(1.e9/hz);
        RigOrigin origin{start,true};
        auto source=[&](double cm,double degrees){
            ns+=period;
            auto input=sample(start,ns);
            for(int i=0;i<2;++i){
                const int side=i?1:-1;
                input.grips[i].pose=toXR({{44+side*cm,30.*side,139},orientation(40,side*degrees,0)});
            }
            return input;
        };
        auto base=source(0,0);
        stable.apply(base,true);
        double pos2=0,angle2=0;
        for(int i=0;i<hz*2;++i){
            const double pulse=std::sin(2*detail::pi*11*i/hz);
            auto in=source(.10*pulse,.20*pulse);
            // Same physical orientation, opposite quaternion hemisphere.
            if(i%2){auto& q=in.grips[1].pose.q;q={-q.x,-q.y,-q.z,-q.w};}
            stable.apply(in,true);
            auto current=buildRig(in,origin,2113,2305);
            REQUIRE(current.valid&&current.predictedNs==in.predictedNs);
            checkPose(current.head,{});
            for(int hand=0;hand<2;++hand){
                REQUIRE(current.grips[hand].valid);
                pos2+=std::pow(current.grips[hand].x-44,2);
                angle2+=std::pow(current.grips[hand].yaw,2);
                checkPose(current.eyes[hand],relative(start,toUE(base.eyes[hand].local.pose)));
                checkPose(current.aims[hand],relative(start,toUE(base.aims[hand].pose)));
            }
        }
        const auto rms=std::sqrt(pos2/(4*hz)),angle=std::sqrt(angle2/(4*hz));
        REQUIRE(rms<.023&&angle<.046);
        std::printf("GRIP %d Hz 11 Hz tremor RMS %.3f mm %.3f deg\n",hz,rms*10,angle);
        auto input=source(.08,14);
        stable.apply(input,true);
        auto out=buildRig(input,origin,2113,2305);
        checkPose(out.grips[0],{{43.92,-30,-27},orientation(0,-14,0)});
        checkPose(out.grips[1],{{44.08,30,-27},orientation(0,14,0)});
        // The fit correction must take effect on the first frame even
        // when absolutely no physical movement has occurred.
        input=source(.08,14);
        stable.apply(input,true);
        out=buildRig(input,origin,2113,2305,{-33,6});
        checkPose(out.grips[1],{{44.08,30,-27},orientation(40,14,0)*orientation(-33,0,-6)});
        input=source(2,14.05);
        stable.apply(input,true);
        out=buildRig(input,origin,2113,2305);
        checkPose(out.grips[1],{{46,30,-27},orientation(0,14.05,0)});
        // Tracking one hand cannot resurrect the missing controller.
        input=source(2.1,14.05);input.grips[0].valid=false;
        stable.apply(input,true);
        out=buildRig(input,origin,2113,2305);
        REQUIRE(!out.grips[0].valid&&out.grips[1].x>46&&out.grips[1].x<46.05);
        input=source(2.1,14.05);
        stable.apply(input,true);
        REQUIRE(close(toUE(input.grips[0].pose).p.x,41.9));
        for(int discontinuity=0;discontinuity<6;++discontinuity){
            auto a=source(.1*discontinuity,0);
            stable.apply(a,true);
            auto b=source(.1*discontinuity+.04,0);
            if(discontinuity==0)b.controllerNs--;
            if(discontinuity==1)b.controllerNs=b.predictedNs=a.predictedNs;
            if(discontinuity==2)b.controllerNs=b.predictedNs=a.predictedNs-1;
            if(discontinuity==3)b.controllerNs=b.predictedNs=a.predictedNs+56000000;
            if(discontinuity==4)b.grips[0].pose.q={0,0,0,0};
            const auto before=b.grips[0].pose;
            stable.apply(b,discontinuity!=5);
            REQUIRE(close(b.grips[0].pose.p,before.p));
            out=buildRig(b,origin,2113,2305);
            if(discontinuity==0||discontinuity==4)REQUIRE(!out.grips[0].valid);
        }
    }
}
void checkReject() {
    const auto a=sample({{0,0,170},{}});
    const auto reject=[](const RigInput& s,int w=960,int h=1080,double m=1.03) {
        RigOrigin origin;
        const Rig rig=buildRig(s,origin,w,h,{},m);
        REQUIRE(!rig.valid && !origin.valid && !rig.eyes[0].valid && !rig.head.valid);
    };
    auto b=a;
    b.eyes[1].predictedNs--;
    reject(b);
    b=a;b.eyes[0].local.valid=false;reject(b);
    b=a;b.head.valid=false;reject(b);
    b=a;b.eyes[1].local=b.eyes[0].local;reject(b);
    b=a;b.eyes[1].local.pose.p.x+=.3;reject(b);
    b=a;b.eyes[0].fov.down=b.eyes[0].fov.up;reject(b);
    b=a;b.eyes[0].fov.up=std::numeric_limits<double>::quiet_NaN();reject(b);
    b=a;b.eyes[1].local.pose.q={0,0,0,0};reject(b);
    reject(a,0);reject(a,1024,-1);reject(a,1024,1024,.99);
    reject(a,1024,1024,std::numeric_limits<double>::infinity());
    RigOrigin origin;
    b=a;b.controllerNs++;
    auto rig=buildRig(b,origin,1024,1024);
    REQUIRE(rig.valid && !rig.grips[0].valid && !rig.aims[0].valid && !rig.grips[1].valid);
    b=a;b.grips[0].valid=false;b.aims[1].valid=false;
    rig=buildRig(b,origin,1024,1024);
    REQUIRE(rig.valid && !rig.grips[0].valid && rig.grips[1].valid);
    REQUIRE(rig.aims[0].valid && !rig.aims[1].valid);
    b=a;b.eyes[0].predictedNs++;
    REQUIRE(!buildRig(b,origin,1024,1024).valid && origin.valid);
    origin.center.q=orientation(18,0,0);
    REQUIRE(!buildRig(a,origin,1024,1024).valid);
}
} // namespace

int main() {
    const int rotations=checkAngles(),rays=checkPair();
    checkReject();checkSteadyGrips();
    std::printf("PASS rig: %d rotations, %d rays, canted eyes, asymmetric UV, calibration, recenter, invalid frames\n",
                rotations,rays);
}
