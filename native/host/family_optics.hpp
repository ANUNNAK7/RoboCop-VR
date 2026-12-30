#pragma once
#include "marker.hpp"

namespace host {

// Only for the opt-in -emulatestereo transport. The headset's own
// xrLocateViews describes its lenses, not the rays rendered by UE.
struct FamilyOptics {
    enum class Model { rogueCity, unfinishedBusiness, unfinishedFixedY };
    static constexpr double topGuard=.026; // relative to the uncropped backbuffer

    // Called after buildRig validates tracking, before the rig is serialized.
    // The UE head is relative to the user's origin (cm). The XR pose is
    // absolute LOCAL space (m). Neither may be derived from the other without
    // the anchor. Rotate the 64 mm baseline in each frame's own basis.
    static bool prepare(Model model,const RigInput& raw,Rig& rig,XrView (&eyes)[2]) noexcept {
        const auto& h=rig.head;
        if(!rig.valid||!h.valid||!raw.head.valid||!unitPose(raw.head.pose)||
           raw.predictedNs<=0||raw.predictedNs!=rig.predictedNs||
           !finite(Vec3{h.x,h.y,h.z})||!finite(Vec3{h.pitch,h.yaw,h.roll}))return false;
        const auto head=xrPose(raw.head.pose);
        const auto& q=head.orientation;
        const auto y=detail::radians(h.yaw),p=detail::radians(h.pitch),r=detail::radians(h.roll);
        const auto cy=std::cos(y),sy=std::sin(y),sr=std::sin(r),cr=std::cos(r),sp=std::sin(p);
        const Vec3 right={cy*sp*sr-sy*cr,sy*sp*sr+cy*cr,-std::cos(p)*sr};
        for(int i=0;i<2;++i){
            const float side=i?.032f:-.032f;
            auto& view=eyes[i].pose;
            view=head;
            view.position.x+=side*(1-2*(q.y*q.y+q.z*q.z));
            view.position.y+=side*2*(q.x*q.y+q.z*q.w);
            view.position.z+=side*2*(q.x*q.z-q.y*q.w);
            const auto displacement=right*(i?3.2:-3.2);
            auto& camera=rig.eyes[i];
            camera=h;
            camera.x+=displacement.x;camera.y+=displacement.y;camera.z+=displacement.z;
            rig.uv[i]={0.,topGuard,1.,1.};
        }
        rig.fovDeg=model==Model::rogueCity?100.:90.;
        return true;
    }

    // The runtime's recommended resolution may differ from the actual
    // backbuffer. Derive the angles from integer pixel EDGES of the subimage.
    // Cropping the metadata at the top changes only angleUp, never the
    // principal point of the original full-height half of this texture.
    static bool crop(Model model,PairInfo& pair,unsigned packedWidth,unsigned height,
                     const XrRect2Di (&rect)[2]) noexcept {
        if(!packedWidth||(packedWidth&1u)||!height||packedWidth>16384||height>16384)return false;
        const int w=int(packedWidth/2),h=int(height);
        const double cx=.5*w,cy=.5*h;
        const double fx=model==Model::rogueCity?cx/std::tan(detail::radians(50.)):cx;
        const double fy=model==Model::rogueCity?cy*(4./3.)/std::tan(detail::radians(50.)):
                        model==Model::unfinishedFixedY?cy/1.125:fx;
        XrFovf fov[2];
        for(int i=0;i<2;++i){
            const auto& a=rect[i];
            if(a.offset.x<i*w||a.offset.x>=(i+1)*w||a.offset.y<std::lround(topGuard*h)||
               a.offset.y>=h||a.extent.width<=0||a.extent.height<=0||
               a.extent.width>(i+1)*w-a.offset.x||a.extent.height>h-a.offset.y)return false;
            const auto l=a.offset.x-i*w-cx, u=cy-a.offset.y;
            const auto r=l+a.extent.width, d=u-a.extent.height;
            if(!(l<0&&r>0&&u>0&&d<0))return false;
            fov[i]={float(std::atan(l/fx)),float(std::atan(r/fx)),
                    float(std::atan(u/fy)),float(std::atan(d/fy))};
        }
        for(int i=0;i<2;++i)pair.eyes[i].fov=fov[i];
        return true;
    }
};

// During first-person Family actions Sequencer animates the camera from
// RoboCop's eyes. Its rays do not rotate with the HMD like gameplay rays.
// Reference the projection to the head at entry so small natural turns
// are handled by XR. Ease into following larger turns rather than exposing
// more and more of the edge of the fixed field of view. Never affect the
// measured game poses, the two FOVs, the eye crops, or the classic rig.
struct FamilyActionPose {
    bool active=false;
    Pose origin{};
    void apply(PairInfo& pair) noexcept {
        const auto left=sample(pair.eyes[0].pose).pose;
        const auto right=sample(pair.eyes[1].pose).pose;
        if(!active){
            origin={(left.p+right.p)*.5,left.q};
            active=true;
        }
        Quat q=origin.q;
        // Use the short quaternion arc even across the +/-180 yaw seam.
        auto delta=conjugate(origin.q)*left.q;
        if(delta.w<0)delta={-delta.x,-delta.y,-delta.z,-delta.w};
        const double degrees=2.*detail::degrees(std::acos(std::clamp(delta.w,0.,1.)));
        if(degrees>4.){
            Vec3 axis;
            if(detail::unit({delta.x,delta.y,delta.z},axis)){
                const double excess=degrees-4.;
                // 4 degrees of free motion, smoothly bounded below 8.
                // Taper the offset to zero on a full about-turn so the
                // sign change at 180 degrees cannot snap the projection.
                const double free=(4.+4.*excess/(4.+excess))*std::min(1.,(180.-degrees)/90.);
                q=q*detail::spin(axis,detail::radians(degrees-free));
                detail::normalise(q);
            }
        }
        for(int i=0;i<2;++i){
            const auto eye=origin.p+rotate(q,{i?.032:-.032,0.,0.});
            pair.eyes[i].pose=xrPose({eye,q});
        }
    }
};
}
