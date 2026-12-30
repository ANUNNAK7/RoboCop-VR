#include "../arms.hpp"
#include "../tracking.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
using namespace rcvr;

[[noreturn]] void fail(const char* expression,int line) {
    std::fprintf(stderr,"FAIL at line %d: %s\n",line,expression);
    std::exit(1);
}
#define REQUIRE(e) do { if (!(e)) fail(#e,__LINE__); } while(false)
bool near(double a,double b) {return std::abs(a-b)<1.e-7;}
bool near(Vec3 a,Vec3 b) {return length(a-b)<1.e-7;}

Quat x(double deg) {return detail::spin({1,0,0},detail::radians(deg));}
Quat y(double deg) {return detail::spin({0,1,0},detail::radians(deg));}
Quat z(double deg) {return detail::spin({0,0,1},detail::radians(deg));}

void checkTracking() {
    const Sample h{{{0,1.6,0},{}},true};
    const Sample r{{{.3,1.5,-.5},x(40)},true};
    const Sample l{{{-.3,1.5,-.5},x(40)},true};
    const Frame f=track(h,l,r,{0,0,160});
    REQUIRE(f.head.valid && f.left.valid && f.right.valid);
    REQUIRE(near(f.left.pose.p,{50,-30,150}));
    REQUIRE(near(rotate(f.right.pose.q,{1,0,0}),{1,0,0}));
    const Frame snapped=track(h,l,r,{23,12,120},90);
    REQUIRE(near(snapped.right.pose.p,{-7,62,110}));
    REQUIRE(near(rotate(snapped.right.pose.q,{1,0,0}),{0,1,0}));
    REQUIRE(near(snapped.yawDeg,90));
    const Pose p{{-.7,1.54,-.48},x(-30)*y(53)*z(27)};
    const Pose round=toXR(toUE(p));
    REQUIRE(near(round.p,p.p) && near(dot(round.q,p.q),1));
    const Vec3 v{.3,.7,.2};
    REQUIRE(near(rotate(toUE(p).q,toUE({v,{}}).p),toUE({rotate(p.q,v),{}}).p));

    Sample bad=r;
    bad.pose.q={0,0,0,0};
    REQUIRE(!track(h,bad,r).left.valid);
    REQUIRE(track(h,bad,r).right.valid);
    REQUIRE(!track(bad,l,r).right.valid);
    bad.pose.q={};
    bad.pose.p={};
    REQUIRE(!track(h,bad,r).left.valid);
    REQUIRE(track(bad,l,r).left.valid); // HMD may coincide with local origin
    bad.pose.p.x=std::numeric_limits<double>::quiet_NaN();
    REQUIRE(!track(h,bad,r).left.valid);
    REQUIRE(!track(h,l,{}).right.valid && !track({},l,r).head.valid);
    for (int angle=0;angle<=97;++angle) {
        const Frame view=track({{{},y(-72)*x(-angle)},true},l,r);
        REQUIRE(near(view.yawDeg,72));
        REQUIRE(near(view.down,std::sin(detail::radians(angle))));
        if (angle>=85) REQUIRE(view.vertical);
    }

    // Same 280 mirrored wrist combinations as tests/test_tracking.lua.
    const double yaws[]={-179,-130,-90,-1,0,45,91,178};
    const double pitches[]={-48,-15,0,25,40,48,72};
    const double rolls[]={-60,-30,0,18,58};
    for (double yaw:yaws) for (double pitch:pitches) for (double roll:rolls) {
        const Sample head{{{},y(-yaw)},true};
        const auto hand=[&](double sign) {
            return Sample{{rotate(y(-yaw),{.2*sign,-.18,-.5}),y(-yaw)*z(sign*roll)*x(pitch)},true};
        };
        Calibration c;
        REQUIRE(neutral(head,hand(-1),hand(1),c));
        REQUIRE(near(c.pitchDeg,-pitch) && near(c.rollDeg,-roll));
        const Frame out=track(head,hand(-1),hand(1),{},-yaw,c.pitchDeg,c.rollDeg);
        REQUIRE(near(rotate(out.left.pose.q,{1,0,0}),{1,0,0}));
        REQUIRE(near(rotate(out.left.pose.q,{0,0,1}),{0,0,1}));
        REQUIRE(near(rotate(out.right.pose.q,{1,0,0}),{1,0,0}));
        REQUIRE(near(rotate(out.right.pose.q,{0,0,1}),{0,0,1}));
    }
    Calibration c{-37,5};
    REQUIRE(!neutral(h,r,l,c) && !neutral(h,{},r,c));
    REQUIRE(near(c.pitchDeg,-37) && near(c.rollDeg,5));
    REQUIRE(near(followBodyYaw(0,30,0,.1),0));
    REQUIRE(near(followBodyYaw(0,-29,0,.1),0));
    REQUIRE(near(followBodyYaw(0,31,0,1./72),1));
    REQUIRE(near(followBodyYaw(0,-31,0,1./72),-1));
    REQUIRE(near(followBodyYaw(0,90,0,5),24));
    REQUIRE(near(followBodyYaw(179,-150,0,1./72),-180));
    for (int hz:{72,90,120}) {
        double body=0;
        for(int i=0;i<hz/2;++i){
            const auto next=followBodyYaw(body,90,0,1./hz);
            REQUIRE(next>=body && next-body<=240./hz+1.e-7 && next<=60);
            body=next;
        }
        REQUIRE(near(body,60));
        REQUIRE(near(followBodyYaw(body,31,0,1./hz),60));
    }
    REQUIRE(near(followBodyYaw(179,-149,32,.01),-149));
    REQUIRE(std::isnan(followBodyYaw(0,0,0,.01,181)));
}

ArmRig makeRig(bool left) {
    const double side=left?-20:20;
    ArmRig rig;
    rig.upper={{0,side,150},z(-6)};
    rig.lower={{27,side,150},y(5)};
    rig.hand={{56,side,150},x(-3)};
    rig.right={0,1,0};
    rig.finger={63,side,150};
    rig.edge={0,0,5};
    rig.cuff={{41.5,side+.8,149},x(5)};
    rig.hasFinger=rig.hasCuff=true;
    return rig;
}
ArmTarget makeTarget(Sample s,bool left,bool support) {
    ArmTarget t;
    t.wrist=s.pose.p;
    t.forward=rotate(s.pose.q,{1,0,0});
    t.up=rotate(s.pose.q,{0,0,1});
    t.left=left;
    t.reach=65;
    t.dt=1./90;
    t.support=support;
    t.offset={2,-3,1};
    return t;
}
void checkIK() {
    const Pose component{{44,-162,18},z(78)};
    const Pose palm{component.p+rotate(component.q,{47,-23,154}),component.q*x(90)};
    const ArmTarget local=armTarget(palm,component,true,1./90);
    REQUIRE(near(local.wrist,{43,-23,154}) && near(local.up,{0,-1,0}));
    REQUIRE(near(local.forward,{1,0,0}) && local.left && near(local.dt,1./90));
    REQUIRE(!armIK({},{},{},0,10).valid);
    const Arm fold=armIK({},{},{},20,20);
    REQUIRE(fold.valid && !fold.clamped && near(fold.elbow,{0,0,-20}));
    const Arm nearFold=armIK({},{1,0,0},{1,0,0},20,24,&fold);
    REQUIRE(nearFold.valid && nearFold.clamped && near(nearFold.wrist,{4,0,0}));
    const Arm far=armIK({},{110,0,0},{1,0,0},27,29);
    REQUIRE(far.valid && far.clamped && near(far.error,54));
    const Arm swivel=armIK({},{35,0,0},{0,0,1},27,29,&far,.01);
    REQUIRE(near(dot(far.bend,swivel.bend),std::cos(.01)));

    const ArmRig rig=makeRig(true);
    ArmTarget t=makeTarget({{{68,-8,152},x(50)},true},true,true);
    ArmPose current;
    for (int i=0;i<20;++i) {
        const ArmPose next=solveArm(rig,t,&current);
        REQUIRE(next.valid && next.rollTracked && next.hasTwist && next.hasCuff);
        REQUIRE(near(next.hand.p,t.wrist));
        REQUIRE(near(dot(next.hand.q,next.hand.q),1));
        REQUIRE(next.shoulderCm<=6 && next.linkRatio<=1.48);
        current=next;
    }
    REQUIRE(near(current.brace,1));
    t.support=false;
    t.wrist=rig.upper.p;
    for (int i=0;i<20;++i) current=solveArm(rig,t,&current);
    REQUIRE(current.valid && near(current.brace,0) && near(current.hand.p,t.wrist));
    t.wrist={200,0,0};
    current=solveArm(rig,t,&current);
    REQUIRE(current.valid && current.ik.clamped && near(current.linkRatio,1.48));
    REQUIRE(!solveArm({},t).valid);
}

// Keep the replay protocol local to this test. 27 input doubles per frame.
bool read(double& value) {return std::scanf("%lf",&value)==1;}
bool read(Vec3& v) {return read(v.x) && read(v.y) && read(v.z);}
bool read(Sample& s) {
    Quat& q=s.pose.q;
    s.valid=read(s.pose.p) && read(q.x) && read(q.y) && read(q.z) && read(q.w);
    return s.valid;
}
void print(double v) {std::printf("%.17g ",v);}
void print(Vec3 v) {print(v.x);print(v.y);print(v.z);}
void print(Quat q) {print(q.x);print(q.y);print(q.z);print(q.w);}
void print(Pose p) {print(p.p);print(p.q);}
void replay() {
    Sample head,left,right;
    Vec3 eye;
    double delta,pitch,roll,body=0;
    ArmPose prior[2];
    ArmRig rigs[2]={makeRig(true),makeRig(false)};
    int i=0;
    while (read(head)) {
        REQUIRE(read(left) && read(right) && read(eye) && read(delta) && read(pitch) && read(roll));
        const Frame f=track(head,left,right,eye,delta,pitch,roll);
        REQUIRE(f.head.valid && f.left.valid && f.right.valid);
        print(f.head.pose.q);print(f.rawYawDeg);print(f.down);print(f.vertical);
        body=followBodyYaw(body,f.yawDeg,i%167==0?30:0,1./90);
        print(body);
        for (int j=0;j<2;++j) {
            const Sample s=j?f.right:f.left;
            ArmTarget t=makeTarget(s,!j,(i+29*j)%88<41);
            print(t.wrist);print(t.forward);print(t.up);
            t.wrist=t.wrist-eye+Vec3{0,0,165};
            const ArmPose a=solveArm(rigs[j],t,&prior[j]);
            REQUIRE(a.valid && a.hasCuff);
            print(a.upper);print(a.lower);print(a.hand);print(a.cuff);
            print(a.shoulderCm);print(a.linkRatio);print(a.twist);print(a.brace);
            print(a.ik.bend);print(a.ik.error);
            prior[j]=a;
        }
        ++i;
        std::putchar('\n');
    }
    REQUIRE(i>0 && std::feof(stdin));
}

// Sparse wrist logs omit the intervening frames, hand axes and torso lean.
// Compare absolute joint positions with independent, unbraced IK solves.
void replayWrists() {
    ArmRig rig;
    ArmTarget t;
    double upper,total,left;
    while (read(rig.upper.p)) {
        REQUIRE(read(rig.right) && read(t.wrist) && read(upper) && read(total) && read(left));
        rig.lower.p=rig.upper.p+Vec3{upper,0,0};
        rig.hand.p=rig.upper.p+Vec3{total,0,0};
        t.left=left==1;
        const ArmPose result=solveArm(rig,t);
        REQUIRE(result.valid);
        print(result.hand.p);print(result.lower.p);print(result.shoulderCm);print(result.linkRatio);
        std::putchar('\n');
    }
    REQUIRE(std::feof(stdin));
}

void benchmark() {
    using Clock=std::chrono::steady_clock;
    struct Input {Sample h,l,r;double yaw;};
    Input frames[512];
    for (int i=0;i<512;++i) {
        const double a=i*(2*detail::pi/512),s=std::sin(a),c=std::cos(a);
        frames[i]={{{{0,1.65,.03*c},y(21*s)*x(8*c)},true},
                   {{{-.26+.1*s,1.44+.2*c,-.54+.1*c},x(32+c*17)*z(-80*s)},true},
                   {{{.24+.12*s,1.46+.2*c,-.44-.17*s},x(43+s*17)*z(24*c)},true},4*s};
    }
    ArmRig l=makeRig(true),r=makeRig(false);
    const Vec3 eye{0,0,165};
    constexpr int n=200000;
    double times[5];
    double checksum=0;
    for (int run=-1;run<5;++run) {
        ArmPose a,b;
        const auto start=Clock::now();
        for (int i=0;i<n;++i) {
            const Input& in=frames[i%512];
            const Frame f=track(in.h,in.l,in.r,eye,in.yaw);
            a=solveArm(l,makeTarget(f.left,true,i%130<95),&a);
            b=solveArm(r,makeTarget(f.right,false,false),&b);
            checksum+=f.yawDeg+a.lower.p.z+b.cuff.p.x+a.hand.q.w+b.lower.q.z;
        }
        const auto stop=Clock::now();
        if (run>=0) times[run]=std::chrono::duration<double,std::micro>(stop-start).count()/n;
        REQUIRE(a.valid && b.valid);
    }
    for (int i=0;i<5;++i) for (int j=i+1;j<5;++j) if (times[i]>times[j]) {
        const double tmp=times[i];times[i]=times[j];times[j]=tmp;
    }
    std::printf("track + solveArm x2, 5 x %d synthesized frames: median %.3f us, range %.3f..%.3f us, checksum %.4f\n",
                n,times[2],times[0],times[4],checksum);
}
} // namespace

int main(int argc,char** argv) {
    if (argc==2 && std::strcmp(argv[1],"--replay")==0) {replay();return 0;}
    if (argc==2 && std::strcmp(argv[1],"--wrists")==0) {replayWrists();return 0;}
    checkTracking();
    checkIK();
    std::puts("PASS tracking, 280 wrist calibrations, body yaw, IK, support, cuff");
    if (argc==2 && std::strcmp(argv[1],"--bench")==0) benchmark();
}
