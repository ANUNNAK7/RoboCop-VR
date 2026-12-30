#pragma once
#include "vendor_output.hpp"
#include "vendor_pose.hpp"

namespace host {
// The engine packet is local to the receiving process. It contains only
// opened device-local resources. Never put COM pointers on the game wire.
struct VendorPacket {
    rcvr::fg::Atlas atlas{};
    rcvr::fg::optics::Frame camera{};
    rcvr::fg::metadata::Evidence evidence{};
    ID3D12Fence* fence{};
    uint64_t completedValue{};
    rcvr::fg::metadata::world::Origin origin{};
    float movement[2][3]{};
    bool hasMovement{};
};
// A new engine source ordinal need not contain a new tracked pose. Commit
// the clock only after matching the packet to the active Direct generation
// and the full host history entry. Repeats must not rewind the baseline.
struct VendorPoseClock {
    uint64_t generation{};
    XrTime predicted{};
    bool advance(uint64_t current,XrTime sample,XrDuration& interval) noexcept {
        interval=0;
        if(!current||sample<=0)return false;
        if(generation==current){
            if(sample<=predicted)return false;
            interval=sample-predicted;
        }
        generation=current;predicted=sample;return true;
    }
};
// Only exact single-float RC origins need the bounded translation check.
// Never persist the adjusted position or weaken the matrix comparisons.
inline rcvr::fg::metadata::Status transferVendorPacket(VendorPacket& packet,FamilyOptics::Model model,
    const rcvr::amd::Config& config,const rcvr::fg::metadata::Confirmed* prior,
    rcvr::fg::metadata::world::Origin priorOrigin,rcvr::fg::metadata::Confirmed& next){
    namespace md=rcvr::fg::metadata;
    md::Confirmed corrected{};
    if(prior&&model==FamilyOptics::Model::rogueCity&&config.infiniteFar&&
       packet.origin==md::world::Origin::relativeZeroTile&&priorOrigin==packet.origin){
        if(!refineVendorHistory(packet.camera,packet.evidence,*prior,corrected,
                                packet.hasMovement?packet.movement:nullptr)){
            packet.atlas.cameraStamp[0]=packet.atlas.cameraStamp[1]={};
            next={};return md::Status::badHistory;
        }
        prior=&corrected;
    }
    return md::transfer(packet.atlas,model,config,packet.camera,packet.evidence,prior,next);
}
struct FamilyVendorInput final : VendorInput {
    using Config=rcvr::amd::Config;
    using Frame=rcvr::fg::optics::Frame;
    using Stamp=rcvr::fg::Stamp;
    using Model=FamilyOptics::Model;
    using Status=rcvr::fg::metadata::Status;
    struct Provider {
        virtual HRESULT select(const StereoFeed&,const Config&,XrTime){return S_OK;}
        // Acquire pins the private resources until release. Do not wait.
        virtual bool acquire(VendorPacket& dst)=0;
        virtual void release(Stamp stamp)=0;
        virtual ~Provider()=default;
    };
    Provider& source;
    const Config config;
    rcvr::fg::metadata::Confirmed last{};
    rcvr::fg::metadata::world::Origin lastOrigin{};
    Status lastStatus{};
    Model model{};
    Stamp pinned{};
    unsigned accepted{},rejected{},late{},fast{};
    unsigned polls{},blocked{},pending{},miss{},unusable{},invalid{},notAcquired{};
    HRESULT lastFailure{};
    VendorPoseClock measured{};
    FamilyVendorInput(rcvr::fg::engine::Runtime& rt,Provider& p,const Config& cfg)
        :VendorInput(rt),source(p),config(cfg){}
    // The owner drains the route and GPU before destroying the provider.
    bool collect(bool runtimeShutdown=false){
        if(!pinned.source)return true;
        if(!runtimeShutdown&&!runtime.ready())return false;
        source.release(pinned);pinned={};return true;
    }
    void suspend()override{
        route.cancel();last={};lastOrigin={};collect();
    }
    void pollSource(const StereoFeed& feed,XrTime time)override{
        ++polls;
        if(!collect()||!route.available()||!runtime.ready()||!feed.family||
           !feed.gpu.showing||!feed.gpu.link||feed.gpu.disabled||feed.gpu.generation<=0){++blocked;return;}
        const auto selected=source.select(feed,config,time);
        if(selected!=S_OK){
            if(selected==E_PENDING)++pending;
            else if(selected==S_FALSE)++miss;
            else if(selected==E_INVALIDARG)++invalid;
            else {lastFailure=selected;++unusable;}
            return;
        }
        VendorPacket packet{};
        if(!source.acquire(packet)){++notAcquired;return;}
        auto& current=packet.camera;
        auto& a=packet.atlas;
        const auto tag=a.stamps[0];
        auto reject=[&](){source.release(tag);++rejected;last={};};
        const auto* pose=feed.history.get(int(current.renderedSeq&255),time);
        if(feed.gpu.waiting&&(feed.gpu.waiting<0||uint64_t(feed.gpu.waiting)!=tag.source||
           feed.gpu.familyPose(feed.gpu.waiting)!=current.renderedSeq)){reject();return;}
        if(!current.renderedSeq||!pose||pose->seq!=current.renderedSeq||!tag.matches(current.stamp)||
           tag.generation!=uint64_t(feed.gpu.generation)||!a.hudless||!a.verifiedMotion||
           !packet.fence||!packet.completedValue||!std::isfinite(a.deltaMs)||a.deltaMs<=0||a.deltaMs>100){
            reject();return;
        }
        // Never allow an endpoint to supply its own predicted pose/time.
        current.pair=*pose;
        // Avoid spending GPU time on an interval that cannot accommodate
        // a midpoint. Observe even the skipped real endpoints, so a stream
        // at full HMD rate never starts alternating warmup submissions.
        XrDuration interval{};
        if(!measured.advance(tag.generation,pose->predicted,interval)){
            lastStatus=Status::badHistory;reject();return;
        }
        auto period=feed.displayPeriod;
        if(period>=6000000&&period<=20000000&&interval>0&&interval<period*3/2){
            ++fast;last={};source.release(tag);return;
        }
        bool contiguous=last.frame.stamp.generation==tag.generation&&last.frame.stamp.source+1==tag.source&&
            model==feed.familyModel&&!a.cut&&pose->predicted>last.frame.pair.predicted&&
            pose->predicted-last.frame.pair.predicted<=55000000;
        if(contiguous)a.deltaMs=float(double(pose->predicted-last.frame.pair.predicted)*1.e-6);
        // Stop at the pair boundary if UE's measured view constants disagree
        // with the pose, render size or history in the direct host.
        rcvr::fg::metadata::Confirmed next{};
        lastStatus=transferVendorPacket(packet,feed.familyModel,config,contiguous?&last:nullptr,lastOrigin,next);
        if(lastStatus!=Status::ok){reject();return;}
        auto hr=enqueue(a,current.renderedSeq,pose->predicted,packet.fence,packet.completedValue);
        if(hr!=S_OK){
            if(hr==E_PENDING)++late;
            // A failed recording cannot authorize producer reuse if the
            // queue has already executed an unconfirmed command list.
            if(hr!=E_PENDING&&!runtime.ready()){pinned=tag;++rejected;last={};return;}
            reject();return;
        }
        pinned=tag;model=feed.familyModel;last=next;lastOrigin=packet.origin;++accepted;
    }
};
}
