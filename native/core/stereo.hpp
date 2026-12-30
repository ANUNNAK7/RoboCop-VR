#pragma once
#include "tracking.hpp"
#include <cstdint>

namespace rcvr {
// Coordinates relative to the recentered HMD. The game anchor is the
// untracked camera (cm, yaw only). Do not apply a second headset rotation.
struct Fov { double left=0,right=0,up=0,down=0; }; // signed angles, radians
struct Projection {
    double sx=0,cx=0,sy=0,cy=0;
    // Row-vector form, for camera coordinates (right, up, forward, 1).
    // Reverse infinite depth, z=1 at near, z=0 at infinity.
    bool matrix(double nearCm,double (&m)[4][4])const noexcept {
        if(!(nearCm>0&&std::isfinite(nearCm)&&sx>0&&sy>0))return false;
        for(auto& row:m)for(double& n:row)n=0;
        m[0][0]=sx;m[1][1]=sy;
        m[2][0]=-cx;m[2][1]=-cy;m[2][3]=1;
        m[3][2]=nearCm;
        return true;
    }
};
inline bool optics(Fov f,Projection& out)noexcept{
    if(!(f.left<f.right&&f.down<f.up&&f.left>-detail::pi/2&&f.right<detail::pi/2&&
         f.down>-detail::pi/2&&f.up<detail::pi/2))return false;
    const auto l=std::tan(f.left),r=std::tan(f.right),d=std::tan(f.down),u=std::tan(f.up);
    if(!(r-l>1e-5&&u-d>1e-5))return false;
    out={2/(r-l),(r+l)/(r-l),2/(u-d),(u+d)/(u-d)};
    return true;
}
struct EyeSample {
    Sample local;  // raw OpenXR metres
    Fov fov;
    std::int64_t predictedNs=0;
};
struct Stereo {
    Pose head{},eyes[2]{};
    Projection optics[2]{};
    std::int64_t predictedNs=0;
    bool valid=false;
};
inline Pose yawAnchor(Vec3 cm,double yawDeg)noexcept{
    return {cm,detail::spin({0,0,1},detail::radians(yawDeg))};
}
inline Pose relative(Pose frame,Pose incoming)noexcept{
    const auto inv=conjugate(frame.q);
    return {rotate(inv,incoming.p-frame.p),inv*incoming.q};
}
inline Pose compose(Pose frame,Pose local)noexcept{
    return {frame.p+rotate(frame.q,local.p),frame.q*local.q};
}
inline bool unitPose(Pose p)noexcept{
    return finite(p.p)&&finite(p.q)&&std::abs(dot(p.q,p.q)-1)<.0001;
}
// Compose both eyes atomically. No fixed IPD or mirrored projection.
// headCm and trackingOrigin are UE axes/cm already, in OpenXR LOCAL.
inline Stereo projectPair(std::int64_t headNs,Pose headCm,const EyeSample (&src)[2],
                          Pose trackingOrigin,Pose worldAnchor)noexcept{
    if(headNs<=0||!unitPose(headCm)||!unitPose(trackingOrigin)||!unitPose(worldAnchor))return {};
    Stereo out;
    out.head=compose(worldAnchor,relative(trackingOrigin,headCm));
    out.predictedNs=headNs;
    for(int i=0;i<2;++i){
        if(src[i].predictedNs!=headNs||!optics(src[i].fov,out.optics[i]))return {};
        const auto eye=detail::convert(src[i].local,false);
        if(!eye.valid||length(eye.pose.p-headCm.p)>20)return {};
        out.eyes[i]=compose(worldAnchor,relative(trackingOrigin,eye.pose));
    }
    const auto offset=rotate(conjugate(out.head.q),out.eyes[1].p-out.eyes[0].p);
    if(!(offset.y>0&&length(offset)<15))return {};
    out.valid=true;
    return out;
}
}
