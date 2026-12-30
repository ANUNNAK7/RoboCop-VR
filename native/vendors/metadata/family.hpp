#pragma once
#include "../optics/family.hpp"
#include "view.hpp"

namespace rcvr::fg::metadata {
// Association must be established by the producer during the SAME scene pass.
// UE FrameNumber, the monotonic stream ordinal, and pose sequence are distinct.
struct Evidence {
    View eyes[2]{};
    Stamp stamps[2]{};
    uint32_t poseSequence[2]{};
    uint32_t sceneFrame{};
};
struct Confirmed {
    optics::Frame frame{};
    View eyes[2]{};
};
enum class Status { ok, badSource, badHistory, badGeometry, badCamera, badTransform };

inline bool sameTransform(const Matrix& observed,const float (&expected)[4][4]) noexcept {
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
        if(!equal(observed.v[i][j],expected[i][j],.00002f))return false;
    return true;
}

// The caller supplies measured camera poses, near/far and host mapping in seed.
// Never scale jitter by the color resolution or derive render regions by
// halving an atlas. Rejected pairs invalidate BOTH camera stamps atomically
// with respect to the calling thread. This is not a cross-thread publisher.
[[nodiscard]] inline Status transfer(Atlas& atlas,optics::Model model,const amd::Config& cfg,
    const optics::Frame& seed,const Evidence& input,const Confirmed* previous,Confirmed& result) noexcept {
    const auto reject=[&](Status status){
        atlas.cameraStamp[0]=atlas.cameraStamp[1]={};
        result={};
        return status;
    };
    const bool reset=!previous||atlas.cut;
    if(!seed.stamp.generation||!seed.stamp.source||!seed.renderedSeq||
       seed.renderedSeq!=seed.pair.seq)return reject(Status::badSource);
    for(const auto& tag:atlas.stamps)if(!seed.stamp.matches(tag))return reject(Status::badSource);
    const auto& z=atlas.depth.desc;
    const auto& v=atlas.velocity.desc;
    const auto& c=atlas.color.desc;
    if(!z.Width||z.Width>16384||!z.Height||z.Height>8192||z.Width!=v.Width||z.Height!=v.Height||
       c.Width!=2ull*cfg.display.width||c.Height!=cfg.display.height||
       cfg.render.width>cfg.display.width||cfg.render.height>cfg.display.height)
        return reject(Status::badGeometry);
    Confirmed next{};
    next.frame=seed;
    for(unsigned i=0;i<2;++i){
        if(!seed.stamp.matches(input.stamps[i])||input.poseSequence[i]!=seed.renderedSeq||
           input.eyes[i].frame!=input.sceneFrame)return reject(Status::badSource);
        auto& m=input.eyes[i];
        auto& r=atlas.regions[i];
        if(!validRegion(m.region)||m.region.x!=r.x||m.region.y!=r.y||
           m.region.width!=r.width||m.region.height!=r.height||
           r.width!=cfg.render.width||r.height!=cfg.render.height||
           r.x+r.width>z.Width||r.y+r.height>z.Height)return reject(Status::badGeometry);
        next.eyes[i]=m;
        const float pixels[]{m.jitter[0]*(.5f*r.width),m.jitter[1]*(-.5f*r.height)};
        for(unsigned j=0;j<2;++j){
            if(!equal(m.jitterPx[j],pixels[j],1.e-6f))return reject(Status::badCamera);
            next.frame.jitterPx[i][j]=pixels[j];
        }
    }
    if(!coherent(input.eyes))return reject(Status::badCamera);
    if(!reset&&!coherent(input.eyes,previous->eyes))return reject(Status::badHistory);
    // Work on a private value so the second eye cannot leave a half-updated
    // Atlas. No texture ownership, motion or UI classification changes here.
    Atlas prepared=atlas;
    const auto status=optics::apply(prepared,model,cfg,next.frame,reset?nullptr:&previous->frame);
    if(status!=optics::Status::ok)
        return reject(status==optics::Status::badHistory?Status::badHistory:Status::badCamera);
    for(unsigned i=0;i<2;++i){
        const auto& m=next.eyes[i];
        auto& cam=prepared.cameras[i];
        if(!sameTransform(m.projectionNoAA,cam.viewToClip))return reject(Status::badTransform);
        if(!reset){
            if(!sameTransform(m.toPrevious,cam.clipToPrevious)||
               !optics::math::inverse(m.toPrevious.v,cam.previousToClip)||
               !optics::math::inverse(cam.previousToClip,m.toPrevious.v))return reject(Status::badTransform);
            // Preserve the measured no-AA reprojection for both the vendor
            // and sparse-motion reconstruction. A warmup keeps identity.
            std::memcpy(cam.clipToPrevious,m.toPrevious.v,sizeof(m.toPrevious.v));
            std::memcpy(prepared.regions[i].clipToPrevious,m.toPrevious.v,sizeof(m.toPrevious.v));
        }
    }
    result=next;
    atlas=prepared;
    return Status::ok;
}
} // namespace rcvr::fg::metadata
