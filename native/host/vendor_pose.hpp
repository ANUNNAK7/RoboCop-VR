#pragma once
#include "../vendors/metadata/camera_pair.hpp"
#include "../vendors/metadata/family.hpp"
#include "../vendors/metadata/world.hpp"

namespace host {
enum class PoseStatus { ok, badScene, badHistory, badTracking, badWorld, badConfig, badLens, badStereo };
namespace vendor_pose_detail {
namespace md=rcvr::fg::metadata;
namespace optics=rcvr::fg::optics;
inline bool worldCamera(const md::world::Sample& measured,RigCamera& result) noexcept {
    result={};
    if(!md::world::valid(measured))return false;
    auto axis=[&](unsigned i){return Vec3{measured.axis[i][0],measured.axis[i][1],measured.axis[i][2]};};
    auto r=axis(0),u=axis(1),f=axis(2);
    auto planar=std::sqrt(f.x*f.x+f.y*f.y);
    auto pitch=std::atan2(f.z,planar);
    auto yaw=planar>1.e-7?std::atan2(f.y,f.x):std::atan2(-r.x,r.y);
    auto roll=planar>1.e-7?std::atan2(-r.z,u.z):0.;
    const auto& p=measured.position;
    RigCamera c{p[0],p[1],p[2],detail::degrees(pitch),detail::degrees(yaw),detail::degrees(roll),true};
    optics::math::Basis b{};
    if(!optics::math::basis(c,b))return false;
    for(unsigned i=0;i<3;++i)if(length(b.axis[i]-axis(i))>5.e-5)return false;
    result=c;return true;
}
inline bool tracking(const PairInfo& h) noexcept {
    auto a=sample(h.eyes[0].pose).pose,b=sample(h.eyes[1].pose).pose;
    if(!unitPose(a)||!unitPose(b)||std::abs(dot(a.q,b.q))<.99999)return false;
    optics::math::Basis eyes[2]{},head{};
    if(!optics::math::basis(h.head,head))return false;
    for(unsigned i=0;i<2;++i){
        if(h.eyes[i].type!=XR_TYPE_VIEW||h.eyes[i].next||
           !optics::math::basis(h.camera[i],eyes[i]))return false;
        for(unsigned j=0;j<3;++j)if(length(eyes[i].axis[j]-head.axis[j])>1.e-5)return false;
    }
    if(!optics::math::stereo(eyes))return false;
    auto centre=(eyes[0].p+eyes[1].p)*.5;
    auto delta=eyes[1].p-eyes[0].p;
    auto width=length(delta);
    // Both LOCAL-space and anchored-camera baselines come from the same
    // FamilyOptics::prepare. Validate that relation without re-centring.
    return length(centre-head.p)<.001&&length(delta-head.axis[0]*width)<.001&&
           length((b.p-a.p)*100.-rotate(a.q,{width,0,0}))<.005;
}
inline bool lens(const md::View& view,bool infinite,float& nearCm,float& farCm) noexcept {
    const auto& p=view.projectionNoAA.v;
    if(infinite?p[2][2]!=0.f:!(p[2][2]<0.f))return false;
    nearCm=float(double(p[3][2])/(1.-double(p[2][2])));
    // A reversed infinite projection has no finite far clip. Both SDK
    // adapters still require a finite metadata value. Keep the 1000 m
    // adapter convention of nvidia/motion_test and amd/amd_fi_test only
    // for infiniteFar. It never replaces the measured projection.
    constexpr float infiniteMetadataCm=100000.f;
    farCm=infinite?infiniteMetadataCm:float(-double(p[3][2])/double(p[2][2]));
    return nearCm>0.f&&farCm>nearCm&&std::isfinite(farCm);
}
} // namespace vendor_pose_detail

// The producer must supply a full sequence from the selected scene, never
// the decoded low byte alone. A later XR prediction cannot repair a gap.
// Call before the real pair is marked submitted, on the history owner.
[[nodiscard]] inline PoseStatus resolveVendorPose(
    const ViewHistory& history,XrTime now,uint32_t fullSequence,
    const rcvr::fg::metadata::CameraPair& pair,const rcvr::fg::metadata::world::Sample (&world)[2],
    const rcvr::fg::metadata::passes::Selection& scene,const rcvr::amd::Config& cfg,
    rcvr::fg::optics::Model model,rcvr::fg::optics::Frame& out) noexcept {
    namespace md=rcvr::fg::metadata;
    namespace lens=rcvr::fg::optics;
    using Model=lens::Model;
    out={};
    if(!pair.matches(scene))return PoseStatus::badScene;
    if(!fullSequence||now<=0)return PoseStatus::badHistory;
    auto* entry=history.get(int(fullSequence&255u),now);
    if(!entry||entry->seq!=fullSequence||entry->predicted<=0)return PoseStatus::badHistory;
    if(!vendor_pose_detail::tracking(*entry))return PoseStatus::badTracking;
    if((model!=Model::rogueCity&&model!=Model::unfinishedBusiness&&model!=Model::unfinishedFixedY)||
       !cfg.reversedZ||cfg.motionIncludesJitter||cfg.display.width>8192||cfg.display.height>16384||
       cfg.render.width>cfg.display.width||cfg.render.height>cfg.display.height||
       cfg.render.width!=scene.scene.width||cfg.render.height!=scene.scene.height||
       (model==Model::rogueCity)!=(scene.scene.layout==trace::Layout::sixTargets))return PoseStatus::badConfig;
    lens::Frame seed{};
    seed.pair=*entry;seed.renderedSeq=fullSequence;
    seed.stamp={pair.frame.generation,pair.frame.source};
    for(unsigned eye=0;eye<2;++eye){
        const auto& v=pair.eyes[eye];
        if(std::memcmp(&v,&world[eye].observation,sizeof(v))||
           !vendor_pose_detail::worldCamera(world[eye],seed.world[eye]))return PoseStatus::badWorld;
        float n{},f{};
        if(!vendor_pose_detail::lens(v,cfg.infiniteFar,n,f)||
           (eye&&(!md::equal(n,seed.nearCm)||!md::equal(f,seed.farCm))))return PoseStatus::badLens;
        if(!eye){seed.nearCm=n;seed.farCm=f;}
        for(unsigned j=0;j<2;++j)seed.jitterPx[eye][j]=v.jitterPx[j];
    }
    if(world[0].origin!=world[1].origin)return PoseStatus::badStereo;
    lens::math::View views[2]{};
    auto status=lens::math::views(seed,model,cfg,views);
    if(status!=lens::Status::ok)return status==lens::Status::badPose?PoseStatus::badStereo:PoseStatus::badLens;
    auto& left=views[0].basis;
    auto& right=views[1].basis;
    for(unsigned k=0;k<3;++k)if(length(left.axis[k]-right.axis[k])>5.e-5)return PoseStatus::badStereo;
    auto& a=entry->camera[0];auto& b=entry->camera[1];
    const double baseline=length(Vec3{b.x-a.x,b.y-a.y,b.z-a.z});
    // Reject a related mirrored, mono or mismatched view. Allow less than
    // a millimetre of single-precision quantisation of world origins.
    if(length((right.p-left.p)-left.axis[0]*baseline)>.08)return PoseStatus::badStereo;
    for(unsigned eye=0;eye<2;++eye)for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
        if(!md::equal(pair.eyes[eye].projectionNoAA.v[i][j],float(views[eye].projection.m[i][j])))
            return PoseStatus::badLens;
    out=seed;return PoseStatus::ok;
}
// RC reports camera origin in one float and ClipToPrevClip from UE's
// higher-precision transforms. With a 0.85 cm near plane, origin quantisation
// at 280 m exceeds the usual clip tolerance even for a slow head turn.
// Reconcile only the relative translation used to CHECK the previous pose.
// Never feed the refined history back into the next interval. Pass it to
// metadata::transfer, which still checks every coefficient and both inverses.
[[nodiscard]] inline bool refineVendorHistory(const rcvr::fg::optics::Frame& current,
    const rcvr::fg::metadata::Evidence& measured,const rcvr::fg::metadata::Confirmed& previous,
    rcvr::fg::metadata::Confirmed& output,const float (*movement)[3]=nullptr) noexcept {
    namespace md=rcvr::fg::metadata;
    namespace lens=rcvr::fg::optics;
    if(&output==&previous||&output.frame==&current)return false;
    output={};
    const auto& prior=previous.frame;
    if(!current.stamp.generation||prior.stamp.generation!=current.stamp.generation||
       !current.stamp.source||!prior.stamp.source||current.stamp.source-1!=prior.stamp.source||
       !current.renderedSeq||!prior.renderedSeq||current.renderedSeq!=current.pair.seq||
       prior.renderedSeq!=prior.pair.seq||current.renderedSeq==prior.renderedSeq||
       uint32_t(current.renderedSeq-prior.renderedSeq)>=0x80000000u||
       prior.pair.predicted<=0||current.pair.predicted<=prior.pair.predicted||
       !md::coherent(measured.eyes,previous.eyes))return false;
    auto reconciled=previous;
    for(unsigned eye=0;eye<2;++eye){
        const auto& v=measured.eyes[eye];
        const auto& old=previous.eyes[eye];
        if(!measured.stamps[eye].matches(current.stamp)||measured.poseSequence[eye]!=current.renderedSeq||
           v.frame!=measured.sceneFrame)return false;
        const auto& p=old.projectionNoAA.v;
        const auto& q=v.projectionNoAA.v;
        if(p[2][0]!=0||p[2][1]!=0||p[2][2]!=0||q[2][2]!=0||p[3][2]!=prior.nearCm||
           q[3][2]!=current.nearCm)return false;
        lens::math::Basis prev{},now{};
        if(!lens::math::basis(prior.world[eye],prev)||!lens::math::basis(current.world[eye],now))return false;
        // Row-vector projection: row 2 of inverse(Pcurrent) is (0,0,0,1/B).
        // Consequently the three translation terms of UE's measured clip
        // transform are exactly deltaPrev * (sxPrev,syPrev,1) / B.
        const auto& row=v.toPrevious.v[2];
        const double b=q[3][2];
        const auto fromClip=prev.axis[0]*(row[0]*b/p[0][0])+prev.axis[1]*(row[1]*b/p[1][1])+
                            prev.axis[2]*(row[3]*b);
        const double mathError=8.*std::numeric_limits<float>::epsilon()*(1.+length(fromClip));
        if(!finite(fromClip)||!std::isfinite(mathError))return false;
        // Use the independent, full-precision per-eye motion whenever UE
        // exposes WorldCameraMovementSinceLastFrame. Older captures only
        // have the transform and the independently quantised endpoints.
        auto delta=fromClip;
        if(movement){
            delta={movement[eye][0],movement[eye][1],movement[eye][2]};
            if(!finite(delta)||length(delta-fromClip)>mathError)return false;
        }
        const auto shifted=now.p-delta;
        if(!finite(shifted))return false;
        auto consistent=[&](double raw,double last,double adjusted){
            // Both inputs must be actual float origins, not an already
            // adjusted history or a different double-float camera model.
            if(double(float(raw))!=raw||double(float(last))!=last)return false;
            auto halfStep=[](double x){
                const float val=std::abs(float(x));
                return .5*(double(std::nextafter(val,std::numeric_limits<float>::infinity()))-val);
            };
            const double bound=halfStep(raw)+halfStep(last)+mathError;
            return bound<.02&&std::abs(adjusted-last)<=bound;
        };
        if(!consistent(now.p.x,prev.p.x,shifted.x)||!consistent(now.p.y,prev.p.y,shifted.y)||
           !consistent(now.p.z,prev.p.z,shifted.z))return false;
        auto& dst=reconciled.frame.world[eye];
        dst.x=shifted.x;dst.y=shifted.y;dst.z=shifted.z;
    }
    output=reconciled;return true;
}
} // namespace host
