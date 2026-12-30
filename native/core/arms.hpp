#pragma once

#include "pose.hpp"

// Component-space arm solver from src/rcvr/arms.lua. All positions are
// absolute in the same skeletal component space, in cm. Use a fresh
// immutable bind pose for the rig (including normalised bone rotations).
namespace rcvr {

struct ArmRig {
    Pose upper, lower, hand;
    Vec3 right;          // torso right, independent of headset rotation
    Vec3 finger;         // middle finger position, if available
    Vec3 edge;           // pinky to index vector, zero disables wrist roll
    Pose cuff;
    bool hasFinger=false, hasCuff=false;
};
struct ArmTarget {
    Vec3 wrist, forward, up;
    bool left=false, follow=true, support=false;
    Vec3 offset;         // tracked controller offset from support pad
    double reach=0, dt=1./60;
};
struct ArmPose {
    Pose upper, lower, hand, cuff;
    Arm ik;
    double shoulderCm=0, linkRatio=1, twist=0, brace=0;
    bool valid=false, hasCuff=false, rollTracked=false, hasTwist=false;
};

// body.lua / align_arm. Pass a valid calibrated palm and the mesh's
// component-to-world pose (unit scale), both in UE cm. The tracked
// palm centre sits 4 cm ahead of the wrist joint along the fingers.
inline ArmTarget armTarget(Pose palm,Pose component,bool left,double dt=1./60) noexcept {
    const Quat inv=conjugate(component.q), hand=inv*palm.q;
    ArmTarget out;
    out.forward=rotate(hand,{1,0,0});
    out.up=rotate(hand,{0,0,1});
    out.wrist=rotate(inv,palm.p-component.p)-out.forward*4;
    out.left=left;
    out.dt=dt;
    return out;
}

namespace detail {
inline bool direction(Vec3 v,Vec3& out,double& distance) noexcept {
    distance=length(v);
    if (!(distance>1.e-6 && std::isfinite(distance))) return false;
    out={v.x/distance,v.y/distance,v.z/distance};
    return true;
}
inline bool direction(Vec3 v,Vec3& out) noexcept {
    double ignored;
    return direction(v,out,ignored);
}
inline bool projected(Vec3 v,Vec3 axis,Vec3& out) noexcept {
    return direction(v-axis*dot(v,axis),out);
}
inline bool turn(Quat q,Vec3 a,Vec3 b,Quat& out) noexcept {
    Vec3 v=cross(a,b);
    double w=1+dot(a,b);
    if (w<1.e-12) {
        v=std::abs(a.x)<.8 ? Vec3{0,a.z,-a.y} : Vec3{-a.z,0,a.x};
        w=0;
    }
    out=Quat{v.x,v.y,v.z,w}*q;
    return normalise(out);
}
constexpr double smooth(double t) noexcept {return t*t*(3-2*t);}
constexpr double positive(double d,double width) noexcept {
    return d < -width ? 0 : d>width ? d : (d+width)*(d+width)/(4*width);
}
// Up to 6 cm of shoulder travel. Keep some bend in the supporting arm
// so its elbow can follow a tilting fore-end even near full extension.
inline void fit(ArmPose& out,const ArmTarget& t,double& a,double& b,double brace) noexcept {
    Vec3 axis;
    double d=0;
    if (direction(t.wrist-out.upper.p,axis,d)) {
        const double total=a+b;
        const double deviation=t.reach>=45 && t.reach<=85 ? t.reach-total : 0;
        const double extra=positive(d-total,5);
        const double bias=deviation*clamp(extra/8,0,1);
        out.shoulderCm=clamp(extra*.78-bias*.14,0,6);
        const double span=d-out.shoulderCm;
        out.linkRatio=clamp(1+(positive(span+.35-total,2)+(bias>0?bias*.06:0))/total,1,1.48);
        if (brace>0) {
            const double bow=.35*total;
            const double ratio=std::sqrt(span*span+bow*bow)/total;
            out.linkRatio+=brace*(clamp(ratio,out.linkRatio,1.48)-out.linkRatio);
        }
        out.upper.p=out.upper.p+axis*out.shoulderCm;
        a*=out.linkRatio;
        b*=out.linkRatio;
    } else d=0;
    const double gap=std::abs(a-b);
    if (gap>0 && d<2*gap) {
        const double trim=gap*(1-smooth(d/(2*gap)))*.5;
        const double shift=a>b ? trim : -trim;
        a-=shift;
        b+=shift;
    }
}
inline Vec3 elbowPole(const ArmRig& rig,const ArmTarget& t,double brace) noexcept {
    Vec3 r;
    const double sign=t.left?-1:1;
    if (!direction({rig.right.x,rig.right.y,0},r)) return {0,sign*.4,-1};
    const Vec3 v=t.wrist-rig.upper.p;
    const double front=clamp((v.x*r.y-v.y*r.x)/44,0,1);
    const double close=1-smooth(front);
    const double crossing=smooth(clamp((-sign*dot(v,r)-4)/18,0,1));
    const double out=sign*(.34+.14*close+(.22+.28*close)*crossing)
        +sign*brace*(.42+.26*front+.18*crossing);
    const double back=.10+(.78-1.65*crossing)*close;
    Vec3 pole{out*r.x-back*r.y,out*r.y+back*r.x,-1};
    if (brace>0) {
        Vec3 normal;
        if (direction(cross(t.up,t.forward),normal)) pole=pole+normal*(sign*.25*brace);
        if (t.support) pole=pole+t.offset*(.60*brace/(18+length(t.offset)));
    }
    return pole;
}

inline bool wrist(const ArmRig& rig,const ArmTarget& t,const ArmPose* last,
                  Vec3 ref,Vec3 aim,ArmPose& out) noexcept {
    Quat delta;
    if (!turn({},ref,aim,delta)) return false;
    Vec3 u,v;
    if (projected(rotate(delta,rig.edge),aim,u) && projected(t.up,aim,v)) {
        delta=spin(aim,std::atan2(dot(aim,cross(u,v)),dot(u,v)))*delta;
        out.rollTracked=true;
    }
    Quat& q=out.hand.q;
    q=delta*rig.hand.q;
    if (!normalise(q)) return false;
    // Keep interpolation on the same quaternion hemisphere across frames.
    if (last && dot(q,last->hand.q)<0) q={-q.x,-q.y,-q.z,-q.w};
    return true;
}

inline void forearmRoll(const ArmRig& rig,const ArmTarget& t,const ArmPose* last,
                        Vec3 axis,Vec3 aim,double brace,ArmPose& out) noexcept {
    const Quat delta=out.lower.q*conjugate(rig.lower.q);
    const bool prior=last && last->hasTwist;
    double target=0;
    Vec3 a,b;
    if (brace<1 && projected(rotate(delta,rig.edge),axis,a) && projected(t.up,axis,b)) {
        const double alignment=clamp(dot(axis,aim)*2,0,1);
        target=1.15*std::atan2(dot(axis,cross(a,b)),1.08+dot(a,b))*alignment;
    }
    if (brace>0) {
        const Quat rel=out.hand.q*conjugate(rig.hand.q)*conjugate(delta);
        double s=dot(Vec3{rel.x,rel.y,rel.z},axis),c=rel.w;
        if (c<0) {s=-s;c=-c;}
        double desired=prior?last->twist:target;
        if (s*s+c*c>.005) {
            if (c<.12 && prior && last->twist*s<0) s=-s;
            desired=clamp(1.02*std::atan2(s,c),-1.35,1.35);
        }
        target+=(desired-target)*brace;
    }
    if (prior) {
        const double step=radians(320)*clamp(t.dt,0,1./30);
        target=last->twist+clamp(target-last->twist,-step,step);
    }
    out.lower.q=spin(axis,target)*out.lower.q;
    out.twist=target;
    out.hasTwist=true;
}
} // namespace detail

// Use one history per side. Reset on loss of tracking, recenter or rig
// change. The support flag may be true even with zero controller offset.
inline ArmPose solveArm(const ArmRig& rig,const ArmTarget& t,const ArmPose* last=nullptr) noexcept {
    using namespace detail;
    if (!finite(rig.right) || !finite(t.wrist) || !finite(t.up) || !finite(t.forward) ||
        !std::isfinite(t.dt) || t.dt<0 || (t.support && !finite(t.offset))) return {};
    if (last && !last->valid) last=nullptr;
    Vec3 upper,lower;
    double a,b;
    if (!direction(rig.lower.p-rig.upper.p,upper,a) ||
        !direction(rig.hand.p-rig.lower.p,lower,b)) return {};

    ArmPose out;
    out.upper.p=rig.upper.p;
    out.brace=clamp((last?last->brace:0)+(t.support?t.dt/.085:-t.dt/.12),0,1);
    const double brace=smooth(out.brace);
    const Vec3 pole=elbowPole(rig,t,brace);
    if (t.follow) fit(out,t,a,b,brace);
    const double step=t.follow?radians(240)*clamp(t.dt,0,1./30):-1;
    out.ik=armIK(out.upper.p,t.wrist,pole,a,b,last?&last->ik:nullptr,step);
    if (!out.ik.valid) return {};
    const double d=length(t.wrist-out.upper.p);
    if (t.follow && d<5) {
        Vec3 n;
        if (!direction(pole,n)) return {};
        const Vec3 rest=out.upper.p+n*a;
        out.ik.elbow=rest+(out.ik.elbow-rest)*smooth(d/5);
    }
    out.lower.p=out.ik.elbow;
    out.hand.p=out.ik.wrist;
    Vec3 up,low,ref,aim;
    if (!direction(out.lower.p-out.upper.p,up) || !direction(out.hand.p-out.lower.p,low))
        return {};
    if (!rig.hasFinger || !direction(rig.finger-rig.hand.p,ref)) ref=lower;
    if (!direction(t.forward,aim)) aim=low;
    if (!turn(rig.upper.q,upper,up,out.upper.q) || !turn(rig.lower.q,lower,low,out.lower.q) ||
        !wrist(rig,t,last,ref,aim,out)) return {};
    if (out.rollTracked && (t.follow || brace>0)) forearmRoll(rig,t,last,low,aim,brace,out);

    if (rig.hasCuff) {
        const Vec3 v=rig.cuff.p-rig.lower.p;
        const double extra=dot(v,lower)*(out.linkRatio-1)*brace;
        const Quat delta=spin(low,out.twist*.22*brace)*(out.lower.q*conjugate(rig.lower.q));
        out.cuff={out.lower.p+rotate(delta,v)+low*extra, delta*rig.cuff.q};
        out.hasCuff=finite(out.cuff.p) && finite(out.cuff.q) && dot(out.cuff.q,out.cuff.q)>0;
    }
    out.valid=finite(out.lower.q) && finite(out.hand.q);
    return out;
}

} // namespace rcvr
