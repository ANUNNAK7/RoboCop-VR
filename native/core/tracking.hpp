#pragma once

#include "pose.hpp"

// Port of src/rcvr/tracking.lua. Quaternions are in xyzw order.
// The caller locates all three spaces at one predicted display time.
namespace rcvr {

// OpenXR (+X right, +Y up, -Z forward, metres) -> UE (cm).
// The basis has negative determinant. The quaternion's imaginary part
// is an axial vector and must also acquire the sign of that determinant.
constexpr Pose toUE(Pose xr) noexcept {
    return {{-100*xr.p.z,100*xr.p.x,100*xr.p.y},
            {xr.q.z,-xr.q.x,-xr.q.y,xr.q.w}};
}
constexpr Pose toXR(Pose ue) noexcept {
    return {{ue.p.y*.01,ue.p.z*.01,-ue.p.x*.01},
            {-ue.q.y,-ue.q.z,ue.q.x,ue.q.w}};
}

struct Sample {
    Pose pose;
    bool valid=false;
};
struct Frame {
    Sample head, left, right;
    double rawYawDeg=0, yawDeg=0, down=0;
    bool vertical=false;
};

struct Calibration {
    double pitchDeg=-40, rollDeg=0;
};

namespace detail {
inline Sample convert(Sample s,bool controller) noexcept {
    if (!s.valid) return {};
    const double n=dot(s.pose.q,s.pose.q), d=dot(s.pose.p,s.pose.p);
    if (!(n>.98 && n<1.02 && d<1.e6) || (controller && d==0)) return {};
    // Both eyes and both hands use unit quaternions, also for float input.
    if (n!=1 && !normalise(s.pose.q)) return {};
    return {toUE(s.pose),true};
}
inline Sample hand(Sample input,Vec3 localHead,Vec3 eye,Quat yaw,Quat correction) noexcept {
    Sample s=convert(input,true);
    if (!s.valid) return {};
    s.pose.p=eye+rotate(yaw,s.pose.p-localHead);
    s.pose.q=yaw*s.pose.q*correction;
    return s;
}
} // namespace detail

// eyeCm is the game's stereo midpoint at the same time as head. Never
// pass an individual eye here. For a standalone room-scale renderer use
// toUE(head.pose).p and zero yawDeltaDeg to preserve reference space.
inline Frame track(Sample head,Sample left,Sample right,Vec3 eyeCm={},
                   double yawDeltaDeg=0,double pitchDeg=-40,double rollDeg=0) noexcept {
    using namespace detail;
    Frame out;
    out.head=convert(head,false);
    if (!out.head.valid || !finite(eyeCm) || !std::isfinite(yawDeltaDeg)) return {};
    const Vec3 localHead=out.head.pose.p;
    const Quat q=out.head.pose.q;
    const Vec3 forward=rotate(q,{1,0,0});
    out.down=clamp(-forward.z,0,1);
    out.vertical=forward.x*forward.x+forward.y*forward.y<.045;
    if (out.vertical) {
        const Vec3 side=rotate(q,{0,1,0});
        out.rawYawDeg=degrees(std::atan2(-side.x,side.y));
    } else out.rawYawDeg=degrees(std::atan2(forward.y,forward.x));
    const double offset=wrap(yawDeltaDeg);
    out.yawDeg=wrap(out.rawYawDeg+offset);
    const Quat yaw=spin({0,0,1},radians(offset));
    out.head.pose={eyeCm,yaw*q};
    if (!std::isfinite(pitchDeg) || !std::isfinite(rollDeg)) return out;
    // Match Tracking:axes. Pitch acts first, then roll around the
    // newly tilted forward axis. Only the roll correction is mirrored.
    const Quat pitch=spin({0,1,0},-radians(pitchDeg));
    const Quat roll=spin({1,0,0},radians(rollDeg));
    out.left=hand(left,localHead,eyeCm,yaw,pitch*conjugate(roll));
    out.right=hand(right,localHead,eyeCm,yaw,pitch*roll);
    return out;
}

// Use RAW input here. Do not feed a frame containing corrected hands
// back into calibration. On a rejected gesture the caller's value stays.
inline bool neutral(Sample head,Sample left,Sample right,Calibration& result) noexcept {
    using namespace detail;
    const Frame f=track(head,left,right,{},0,0,0);
    if (!f.left.valid || !f.right.valid) return false;
    const Quat base=spin({0,0,1},-radians(f.rawYawDeg));
    const Vec3 a=rotate(base,f.left.pose.p), b=rotate(base,f.right.pose.p);
    if (a.x<24 || b.x<24 || a.x>95 || b.x>95 || std::abs(a.x-b.x)>16 ||
        a.z< -55 || b.z< -55 || a.z>12 || b.z>12 || std::abs(a.z-b.z)>12 ||
        b.y-a.y<14 || b.y-a.y>85) return false;
    const auto estimate=[base](Quat q,int sign,Calibration& t) noexcept {
        q=base*q;
        const Vec3 forward=rotate(q,{1,0,0}), up=rotate(q,{0,0,1});
        const double pitch=std::atan2(-forward.z,up.z);
        const double c=std::cos(pitch),s=std::sin(pitch);
        const Vec3 flat=forward*c+up*s;
        t.pitchDeg=degrees(pitch);
        t.rollDeg=sign*degrees(std::atan2(cross(forward,up).z,up.z*c-forward.z*s));
        return flat.x>=.75 && std::abs(flat.y)<=.65 && std::abs(t.pitchDeg)<=80 &&
            std::abs(t.rollDeg)<=70;
    };
    Calibration l,r;
    if (!estimate(f.left.pose.q,-1,l) || !estimate(f.right.pose.q,1,r) ||
        std::abs(l.pitchDeg-r.pitchDeg)>20 || std::abs(l.rollDeg-r.rollDeg)>30)
        return false;
    result={.5*(l.pitchDeg+r.pitchDeg),.5*(l.rollDeg+r.rollDeg)};
    return true;
}
} // namespace rcvr
