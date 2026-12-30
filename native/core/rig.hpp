#pragma once

#include "tracking.hpp"
#include "stereo.hpp"

namespace rcvr {

// All poses are from the same OpenXR LOCAL space, in metres. Only eyes
// and head are mandatory. Never reuse controllers from another sample.
struct RigInput {
    std::int64_t predictedNs=0, controllerNs=0;
    Sample head{};
    EyeSample eyes[2]{};
    Sample grips[2]{}, aims[2]{};
};

// Damp only small controller deviations, in stationary OpenXR LOCAL
// coordinates. This precedes wrist calibration, IK, contact tests and
// weapon recoil. Head/eye samples and the runtime's aim paths stay raw.
struct GripStabilizer {
    struct Hand { Pose local; std::int64_t ns=0; } hands[2];
    void apply(RigInput& src,bool live) noexcept {
        const auto ns=src.predictedNs;
        if(!live||ns<=0||src.controllerNs!=ns){*this={};return;}
        for(int i=0;i<2;++i){
            auto& history=hands[i];
            const auto grip=detail::convert(src.grips[i],true);
            if(!grip.valid){history={};continue;} // never bridge tracking loss
            auto measured=grip.pose; // UE centimetres, still in tracking space
            const auto elapsed=ns-history.ns;
            if(history.ns&&elapsed>=1000000&&elapsed<=55000000){
                const auto& prior=history.local;
                const auto delta=measured.p-prior.p;
                auto& q=measured.q;
                const auto& r=prior.q;
                const auto cosine=dot(r,q);
                // Use both channels to recognise a deliberate movement. A
                // fast turn also releases position, so the wrist pivot and
                // grip stay rigid. 8*(1-|dot|) approximates angle squared.
                constexpr double turn=detail::radians(1.0),distance=.45;
                const double amount2=std::fmax(dot(delta,delta)/(distance*distance),
                    8*(1-std::abs(cosine))/(turn*turn));
                if(amount2<1){
                    const double u=detail::clamp((std::sqrt(amount2)-.26)/.74,0,1);
                    const double keep=(1-u*u*(3-2*u))*std::exp(-17*elapsed*1.e-9);
                    measured.p=measured.p-delta*keep;
                    const double s=cosine<0?-keep:keep;
                    q={q.x*(1-keep)+r.x*s,q.y*(1-keep)+r.y*s,
                       q.z*(1-keep)+r.z*s,q.w*(1-keep)+r.w*s};
                    detail::normalise(q);
                    src.grips[i].pose=toXR(measured);
                }
            }
            history={measured,ns};
        }
    }
};

struct RigOrigin {
    Pose center{};            // UE cm, yaw only
    bool valid=false;
};

struct RigCamera {
    double x=0, y=0, z=0;     // UE cm
    double pitch=0, yaw=0, roll=0; // UE FRotator, degrees
    bool valid=false;
};

// Texture edges, top-left origin, relative to ONE eye's capture.
// Apply any side-by-side atlas scale and offset after this mapping.
struct CaptureUV {
    double u0=0, v0=0, u1=1, v1=1;
};

struct Rig {
    RigCamera head{}, eyes[2]{}, grips[2]{}, aims[2]{};
    CaptureUV uv[2]{};
    double fovDeg=0;          // shared symmetric horizontal FOV
    std::int64_t predictedNs=0;
    bool valid=false;
};

// UE Rotator = intrinsic yaw(+Z), pitch(-Y), roll(-X). Project onto
// horizontal right to avoid dividing by cos(pitch) for the roll angle.
inline RigCamera asRigCamera(Pose p) noexcept {
    using namespace detail;
    if (!unitPose(p) || !normalise(p.q)) return {};
    const Vec3 f=rotate(p.q,{1,0,0}), r=rotate(p.q,{0,1,0}), u=rotate(p.q,{0,0,1});
    const double planar=std::sqrt(f.x*f.x+f.y*f.y);
    const double pitch=degrees(std::atan2(f.z,planar));
    double yaw,roll;
    if (planar>1.e-10) {
        yaw=degrees(std::atan2(f.y,f.x));
        const Vec3 side{-f.y,f.x,0};
        roll=degrees(std::atan2(dot(side,u),dot(side,r)));
    } else {
        // At +/-90 degrees pitch the two angles describe the same axis.
        yaw=degrees(std::atan2(-r.x,r.y));
        roll=0;
    }
    return {p.p.x,p.p.y,p.p.z,pitch,wrap(yaw),wrap(roll),true};
}

namespace detail {
// Each camera retains the exact orientation of its own OpenXR eye,
// including any cant. Thus a point in an eye frustum has camera-space
// direction (1, tan(horizontal), tan(vertical)) in BOTH projections.
// The only resampling required is a per-eye affine map in tangent space.
inline bool captureOptics(const Stereo& stereo,int width,int height,double margin,Rig& rig) noexcept {
    if (width<=0 || height<=0 || !(margin>=1 && std::isfinite(margin))) return false;
    const double aspect=double(width)/height;
    double halfX=0;
    for (const auto& p:stereo.optics) {
        // A projection's left and right tangents are (cx +/- 1) / sx.
        const double x=(1+std::abs(p.cx))/p.sx;
        const double y=(1+std::abs(p.cy))/p.sy;
        if (x>halfX) halfX=x;
        if (y*aspect>halfX) halfX=y*aspect;
    }
    halfX*=margin;
    const double halfY=halfX/aspect;
    rig.fovDeg=2*degrees(std::atan(halfX));
    if (!(rig.fovDeg>0 && rig.fovDeg<180 && halfY>0)) return false;
    for (int i=0;i<2;++i) {
        const auto& p=stereo.optics[i];
        const double a=.5/(halfX*p.sx), b=.5/(halfY*p.sy);
        auto& uv=rig.uv[i];
        uv={clamp(.5+(p.cx-1)*a,0,1),clamp(.5-(p.cy+1)*b,0,1),
            clamp(.5+(p.cx+1)*a,0,1),clamp(.5-(p.cy-1)*b,0,1)};
        if (!(uv.u1>uv.u0 && uv.v1>uv.v0)) return false;
    }
    return true;
}
} // namespace detail

// width/height are the size of one symmetric capture before side-by-side
// packing. The first complete pair sets the origin. Reset origin={} when
// the reference space changes. The game adds its player translation and
// body yaw once. Eye rotations already contain the complete head rotation.
inline Rig buildRig(const RigInput& src,RigOrigin& origin,int captureW,int captureH,
                    Calibration cal={},double margin=1.03) noexcept {
    const bool current=src.controllerNs==src.predictedNs;
    const auto frame=track(src.head,current?src.grips[0]:Sample{},current?src.grips[1]:Sample{},
                           toUE(src.head.pose).p,0,cal.pitchDeg,cal.rollDeg);
    if (!frame.head.valid) return {};
    const Pose head=frame.head.pose;
    const Pose center=origin.valid?origin.center:yawAnchor(head.p,frame.rawYawDeg);
    if (std::abs(center.q.x)>1.e-7 || std::abs(center.q.y)>1.e-7) return {};
    const auto stereo=projectPair(src.predictedNs,head,src.eyes,center,{});
    if (!stereo.valid) return {};
    Rig out;
    if (!detail::captureOptics(stereo,captureW,captureH,margin,out)) return {};
    out.head=asRigCamera(stereo.head);
    if (!out.head.valid) return {};
    for (int i=0;i<2;++i) {
        out.eyes[i]=asRigCamera(stereo.eyes[i]);
        if (!out.eyes[i].valid) return {};
        if (!current) continue;
        const Sample& grip=i?frame.right:frame.left;
        if (grip.valid) out.grips[i]=asRigCamera(relative(center,grip.pose));
        // An aim ray has its own runtime orientation, no wrist correction.
        const Sample aim=detail::convert(src.aims[i],true);
        if (aim.valid) out.aims[i]=asRigCamera(relative(center,aim.pose));
    }
    out.predictedNs=stereo.predictedNs;
    out.valid=true;
    origin={center,true};
    return out;
}
} // namespace rcvr
