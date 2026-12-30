#pragma once
#include "vendor_source.hpp"
#include "vendor_scene.hpp"
#include "vendor_direct.hpp"
#include "vendor_wire.hpp"
#include "../vendors/readout/color.hpp"

namespace host {
// Serialized on the XR thread. A successful offer pins the private Z/MV pair
// AND the immutable HUD-less color until retiredSource reaches this source.
// The coverage read, the vendor read and the return to UE share one lease.
class FamilyPlaneProvider final : public FamilyVendorInput::Provider {
    using Stamp=rcvr::fg::Stamp;
    using Report=rcvr::fg::metadata::coverage::Report;
    using Config=rcvr::amd::Config;
    using Texture=rcvr::amd::Texture;
    using PlaneView=rcvr::readout::PlaneView;
    using ColorView=rcvr::readout::ColorView;
    template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
    struct Work {
        rcvr::fg::metadata::coverage::Probe probe;
        Ref<ID3D12CommandQueue> queue;
        Ref<ID3D12CommandAllocator> alloc;
        Ref<ID3D12GraphicsCommandList> list;
        VendorScene scene{};
        Config config{};
        bool running{},discard{};
        HRESULT init(ID3D12Device* d,ID3D12CommandQueue* direct){
            if(direct&&!rcvr::readout::planes::direct(d,direct))return E_INVALIDARG;
            auto hr=probe.init(d);
            if(hr!=S_OK)return hr;
            if(direct)queue=direct;
            else{
                D3D12_COMMAND_QUEUE_DESC desc{};
                desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
                hr=d->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue));
                if(hr!=S_OK)return hr;
            }
            hr=d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc));
            if(hr!=S_OK)return hr;
            hr=d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&list));
            return hr==S_OK?list->Close():hr;
        }
    };
    rcvr::readout::PlaneReader planes_;
    rcvr::readout::ColorReader colors_;
    Ref<ID3D12Device> device_;
    Ref<ID3D12Resource> color_;
    std::unique_ptr<Work> work_;
    VendorPacket packet_{};
    Report report_{};
    uint64_t generation_{},retired_{};
    LONG64 token_{};
    int slot_{};
    bool offered_{},held_{},broken_{},transport_{};
    std::unique_ptr<VendorWire> wire_;
    HRESULT prepare(ID3D12Device* d,uint64_t generation,ID3D12CommandQueue* direct){
        std::unique_ptr<Work> w(new(std::nothrow)Work{});
        auto hr=w?w->init(d,direct):E_OUTOFMEMORY;
        if(hr!=S_OK){planes_.retire();return hr;}
        work_=std::move(w);
        device_=d;generation_=generation;retired_=0;broken_=false;report_={};
        return S_OK;
    }
    HRESULT retirePair(){
        if(coveragePending())return E_PENDING;
        auto hr=transport_?colors_.releaseAfterGpuIdle():S_OK;
        if(hr==S_OK)hr=planes_.releaseAfterGpuIdle();
        if(hr!=S_OK){broken_=true;return hr;}
        retired_=packet_.camera.stamp.source;
        packet_={};color_.Reset();held_=offered_=false;
        work_->scene={};work_->config={};work_->discard=false;
        return S_OK;
    }
    HRESULT drop(HRESULT result){
        auto hr=retirePair();
        return hr==S_OK?result:hr;
    }
    // Neither texture is acknowledged until BOTH are ready and every
    // submitted reader has finished. No early reservation on a missing peer.
    HRESULT lockPlanes(uint64_t source,PlaneView& view,const ColorView* expected=nullptr){
        ColorView peek{};
        if(transport_&&!expected){
            auto hr=colors_.peek(source,peek);
            if(hr!=S_OK)return hr;
            expected=&peek;
        }
        auto hr=planes_.acquire(source,view);
        if(hr!=S_OK||!transport_)return hr;
        ColorView locked{};
        hr=colors_.acquire(source,locked);
        // A conforming writer cannot change the image or advance its fence
        // between peek and lock. A protocol violation quarantines the slot.
        if(hr!=S_OK||locked.color!=expected->color||locked.produced!=expected->produced||
           locked.generation!=generation_||locked.ordinal!=source){
            broken_=true;
            return FAILED(hr)&&hr!=E_PENDING?hr:E_UNEXPECTED;
        }
        return S_OK;
    }
    HRESULT pin(const Texture& image,const rcvr::fg::optics::Frame& camera,
                ID3D12Fence* colorReady,uint64_t value,
                const rcvr::fg::metadata::Evidence& evidence,PlaneView& view){
        if(broken_||!device_||!colorReady||!value||value==UINT64_MAX)return E_INVALIDARG;
        if(offered_||held_||coveragePending())return E_PENDING;
        const auto tag=camera.stamp;
        if(tag.generation!=generation_||tag.source<=retired_||!camera.renderedSeq||
           !image.resource||image.device!=device_.Get()||
           image.state!=D3D12_RESOURCE_STATE_COPY_SOURCE)return E_INVALIDARG;
        for(unsigned i=0;i<2;++i)
            if(!tag.matches(evidence.stamps[i])||evidence.poseSequence[i]!=camera.renderedSeq||
               evidence.eyes[i].frame!=evidence.sceneFrame)return E_INVALIDARG;
        if(!rcvr::readout::planes::belongs(device_.Get(),colorReady))return E_INVALIDARG;
        const auto done=colorReady->GetCompletedValue();
        if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(done<value)return E_PENDING;
        auto color=Texture::owned(image.resource,device_.Get(),image.state);
        if(!color.resource||color.desc.Width!=image.desc.Width||color.desc.Height!=image.desc.Height||
           color.desc.Format!=image.desc.Format||color.desc.MipLevels!=1||
           !rcvr::readout::planes::shape(color.desc,UINT(color.desc.Width),color.desc.Height))return E_INVALIDARG;
        const ColorView expected{image.resource,colorReady,tag.generation,value,image.state};
        HRESULT hr=lockPlanes(tag.source,view,&expected);
        if(hr!=S_OK)return hr;
        packet_.camera=camera;packet_.evidence=evidence;
        packet_.atlas.color=color;color_=color.resource;
        packet_.atlas.depth=Texture::owned(view.depth,device_.Get(),view.state);
        packet_.atlas.velocity=Texture::owned(view.velocity,device_.Get(),view.state);
        packet_.fence=view.produced;packet_.completedValue=view.ordinal;
        if(!packet_.atlas.depth.resource||!packet_.atlas.velocity.resource||view.ordinal!=tag.source)
            return drop(E_INVALIDARG);
        return S_OK;
    }
    void publish(rcvr::fg::Atlas atlas){
        atlas.color=packet_.atlas.color;
        atlas.depth=packet_.atlas.depth;
        atlas.velocity=packet_.atlas.velocity;
        packet_.atlas=atlas;offered_=true;
    }
public:
    // The owner drains on close(). An unconfirmed submission must not free
    // its allocator or signal the shared return fence on device failure.
    ~FamilyPlaneProvider() override{if(coveragePending())(void)work_.release();}
    HRESULT openNamed(ID3D12Device* d,LONG64 token,LONG64 generation,int slot,LUID adapter,UINT w,UINT h,
                      ID3D12CommandQueue* direct=nullptr){
        if(!d||token<=0||generation<=0||slot<0||device_)return E_INVALIDARG;
        auto hr=planes_.openNamed(d,token,generation,slot,adapter,w,h);
        if(hr==S_OK)hr=prepare(d,uint64_t(generation),direct);
        if(hr==S_OK){token_=token;slot_=slot;}
        return hr;
    }
    HRESULT open(ID3D12Device* d,uint64_t generation,const rcvr::readout::PlaneHandles& handles,
                 ID3D12CommandQueue* direct=nullptr){
        if(!d||!generation||device_)return E_INVALIDARG;
        auto hr=planes_.open(d,handles);
        return hr==S_OK?prepare(d,generation,direct):hr;
    }
    // Attach once, before the first scene. Named transports must come from
    // exactly the same Direct session and ring slot as the imported Z/MV.
    HRESULT openColor(const rcvr::readout::ColorHandles& handles){
        if(!device_||broken_||token_||retired_||offered_||held_||coveragePending()||transport_)return E_INVALIDARG;
        auto hr=colors_.open(device_.Get(),generation_,handles);
        transport_=hr==S_OK;
        return hr;
    }
    HRESULT openColorNamed(LONG64 token,LONG64 generation,int slot,LUID adapter,UINT w,UINT h,DXGI_FORMAT format){
        if(!device_||broken_||!token_||token!=token_||slot!=slot_||generation<=0||uint64_t(generation)!=generation_||
           retired_||offered_||held_||coveragePending()||transport_)return E_INVALIDARG;
        auto hr=colors_.openNamed(device_.Get(),token,generation,slot,adapter,w,h,format);
        transport_=hr==S_OK;
        return hr;
    }
    // Open once as part of slot preparation. No IPC handle creation or
    // waiting on the display path. Standalone transport tests can still
    // supply a sealed frame through offerDirect().
    HRESULT openWire(){
        if(!device_||!token_||!transport_||wire_||broken_||retired_||offered_||held_||coveragePending())
            return E_INVALIDARG;
        std::unique_ptr<VendorWire> w(new(std::nothrow)VendorWire{});
        if(!w)return E_OUTOFMEMORY;
        auto hr=w->open(token_,LONG64(generation_),slot_,false);
        if(hr==S_OK)wire_=std::move(w);
        return hr;
    }
    // Prime the private coverage probe only. No XR lease is granted here:
    // the ring still requires a successful select() on the exact Direct
    // ordinal before it exposes the result to the interpolation runtime.
    HRESULT prime(const StereoFeed& feed,const Config& cfg,XrTime now,LONG64 ordinal){
        const auto& d=feed.gpu;
        if(!wire_||broken_||!transport_||!device_||held_||offered_||coveragePending()||
           d.waiting||ordinal<=0||ordinal<=d.read||ordinal>0x7fffffff||!d.link||!d.tags||
           d.token!=token_||uint64_t(d.generation)!=generation_||!d.showing||d.disabled||
           int((ordinal-1)%rcvr::direct::ringSize)!=slot_||uint64_t(ordinal)<=retired_)return S_FALSE;
        const auto pose=d.familyPose(ordinal);
        if(!pose)return E_PENDING;
        DirectVendorFrame f{};
        auto hr=wire_->read(uint64_t(ordinal),pose,f);
        return hr==S_OK?prepareDirect(f,cfg,feed,now,true):hr;
    }
    HRESULT select(const StereoFeed& feed,const Config& cfg,XrTime now)override{
        if(!wire_)return S_OK;
        if(broken_||!transport_||!device_)return E_UNEXPECTED;
        const auto& d=feed.gpu;
        const auto ordinal=d.waiting;
        if(ordinal<=0||ordinal<=d.read||ordinal>0x7fffffff||!d.link||!d.tags||d.token!=token_||
           uint64_t(d.generation)!=generation_||!d.showing||d.disabled)return E_INVALIDARG;
        if(held_)return E_PENDING;
        const auto src=uint64_t(ordinal);
        if(coveragePending()||offered_){
            const auto prior=packet_.camera.stamp.source;
            if(prior>src)return E_PENDING;
            if(prior==src){
                if(d.familyPose(ordinal)!=packet_.camera.renderedSeq||
                   rcvr::direct::load(d.link->generation)!=d.generation||
                   rcvr::direct::load(d.link->token)!=token_)return E_INVALIDARG;
                return pollCoverage();
            }
            auto hr=skip(prior);
            if(hr!=S_OK)return hr;
        }
        if(int((src-1)%rcvr::direct::ringSize)!=slot_||src<=retired_)return S_FALSE;
        const auto pose=d.familyPose(ordinal);
        if(!pose)return E_PENDING;
        DirectVendorFrame f{};
        auto hr=wire_->read(src,pose,f);
        return hr==S_OK?offerDirect(f,cfg,feed,now):hr;
    }
    HRESULT offerScene(const VendorScene& scene,const Config& cfg){
        if(!device_||broken_||!transport_)return E_UNEXPECTED;
        if(offered_||held_||coveragePending())return E_PENDING;
        const auto tag=scene.pose.stamp;
        if(tag.generation!=generation_||tag.source<=retired_||!tag.matches(scene.color.stamp)||
           scene.color.image.resource)return E_INVALIDARG;
        ColorView color{};
        auto hr=colors_.peek(tag.source,color);
        if(hr!=S_OK)return hr;
        auto bound=scene;
        bound.color.image=Texture::owned(color.color,device_.Get(),color.state);
        return submitScene(bound,cfg,color.produced,color.ordinal);
    }
    // Called on the history owner before committing this source to XR.
    // The full sequence and world constants refer to the same pass. Ignore
    // externally supplied seed poses, camera evidence and coverage masks.
    HRESULT offerMeasured(const VendorScene& scene,const Config& cfg,
                          const rcvr::fg::metadata::CameraPair& pair,
                          const rcvr::fg::metadata::world::Sample (&world)[2],
                          const ViewHistory& history,XrTime now,FamilyOptics::Model model){
        if(!device_||broken_||!transport_)return E_UNEXPECTED;
        if(offered_||held_||coveragePending())return E_PENDING;
        auto bound=scene;
        if(world[0].hasMovement!=world[1].hasMovement||
           resolveVendorPose(history,now,scene.color.sequence,pair,world,scene.passes,cfg,model,bound.pose)
               !=PoseStatus::ok||!bound.bindCameras(pair))return E_INVALIDARG;
        auto hr=offerScene(bound,cfg);
        if(hr==S_OK){
            packet_.origin=world[0].origin;
            packet_.hasMovement=world[0].hasMovement;
            if(packet_.hasMovement)for(unsigned i=0;i<2;++i)
                std::memcpy(packet_.movement[i],world[i].movement,sizeof(packet_.movement[i]));
        }
        return hr;
    }
    // Called with the completed presentation record, before history.submit.
    // The full marker and private D3D12 textures must belong to one slot.
    HRESULT offerDirect(const DirectVendorFrame& frame,const Config& cfg,const StereoFeed& feed,XrTime now){
        return prepareDirect(frame,cfg,feed,now,false);
    }
private:
    HRESULT prepareDirect(const DirectVendorFrame& frame,const Config& cfg,const StereoFeed& feed,XrTime now,bool prime){
        const auto& d=feed.gpu;
        const auto src=frame.cameras.frame.source;
        if(!feed.family||!d.showing||d.disabled||!d.tags||!token_||d.token!=token_||!d.link||
           d.generation<=0||uint64_t(d.generation)!=generation_||!src||src>0x7fffffffu||
           d.greenShift!=12||frame.width!=d.width||frame.height!=d.pairHeight||
           frame.format!=DXGI_FORMAT_R10G10B10A2_UNORM||
           int((src-1)%rcvr::direct::ringSize)!=slot_)return E_INVALIDARG;
        // receive() may intentionally choose an older surface to close a
        // presentation gap. Only its outstanding lease can authorize FG.
        auto selected=[&]{
            const auto sent=rcvr::direct::load(d.link->published);
            const auto candidate=LONG64(src);
            return (prime?d.waiting==0:d.waiting==candidate)&&d.read<candidate&&sent>=candidate&&
                   sent-candidate<rcvr::direct::ringSize&&
                   rcvr::direct::load(d.link->generation)==d.generation&&
                   rcvr::direct::load(d.link->token)==token_;
        };
        if(!selected())return E_INVALIDARG;
        VendorScene scene{};
        auto hr=frame.join(d,cfg,scene);
        if(hr!=S_OK)return hr;
        if(!selected())return E_INVALIDARG;
        return offerMeasured(scene,cfg,frame.cameras,frame.world,feed.history,now,feed.familyModel);
    }
public:
    // Legacy callers own a separate immutable non-transport texture. Never
    // allow that path to bypass the matched private-color fence.
    HRESULT offerScene(const VendorScene& scene,const Config& cfg,ID3D12Fence* colorReady,uint64_t value){
        if(transport_)return E_INVALIDARG;
        return submitScene(scene,cfg,colorReady,value);
    }
private:
    // S_OK accepts a single pending scene. Never wait here. A subsequent
    // acquire() or pollCoverage() promotes it only after the probe fence.
    HRESULT submitScene(const VendorScene& scene,const Config& cfg,ID3D12Fence* colorReady,uint64_t value){
        if(!device_||broken_)return E_UNEXPECTED;
        if(offered_||held_||coveragePending())return E_PENDING;
        const auto tag=scene.pose.stamp;
        const auto& selection=scene.passes;
        const auto& layout=selection.scene;
        const auto& color=scene.color;
        rcvr::fg::Atlas geometry{};
        if(!familyPasses::validSelection(selection)||!scene.frame.same(selection.z.frame)||
           tag.generation!=scene.frame.generation||tag.source!=scene.frame.source||
           !tag.matches(color.stamp)||!color.hudless||color.eyes!=3||!scene.verifiedMotion||
           color.sequence!=scene.pose.renderedSeq||color.sceneFrame!=scene.views.sceneFrame||
           !rcvr::fg::metadata::coherent(scene.views.eyes)||
           !std::isfinite(scene.deltaMs)||scene.deltaMs<=0||scene.deltaMs>100||
           layout.width!=cfg.render.width||layout.height!=cfg.render.height||
           (layout.layout==rcvr::trace::Layout::sixTargets?layout.atlasWidth!=2824:layout.atlasWidth!=4224)||
           !rcvr::nvidia::rawRegions(geometry,cfg,layout.atlasWidth,layout.atlasHeight,layout.x)||
           color.image.desc.Width!=2ull*cfg.display.width||color.image.desc.Height!=cfg.display.height||
           color.image.desc.Format!=cfg.colorFormat||
           (cfg.colorFormat!=DXGI_FORMAT_R8G8B8A8_UNORM&&cfg.colorFormat!=DXGI_FORMAT_R10G10B10A2_UNORM))
            return E_INVALIDARG;
        for(unsigned i=0;i<2;++i){
            const auto& r=scene.views.eyes[i].region;
            const auto& p=geometry.regions[i];
            if(r.x!=p.x||r.y!=p.y||r.width!=p.width||r.height!=p.height)return E_INVALIDARG;
        }
        // A missing plane mask is supplied by our own matched GPU read.
        // An explicitly partial receipt is already sufficient to reject.
        const auto receipt=[&](const familyPasses::Receipt& r,const familyPasses::Ticket& t){
            return r.ticket.same(t)&&r.generation==tag.generation&&r.source==tag.source&&
                   r.queue==selection.queue&&!r.replayed&&r.sceneFrame==color.sceneFrame&&
                   r.poseSequence==color.sequence&&(r.eyes==0||r.eyes==3);
        };
        if(!receipt(scene.z,selection.z)||!receipt(scene.mv,selection.mv)||
           !receipt(scene.rgb,selection.rgb)||scene.rgb.eyes!=3)return E_INVALIDARG;
        if(!scene.z.complete||!scene.mv.complete||!scene.rgb.complete)return E_PENDING;
        PlaneView view{};
        HRESULT hr=pin(color.image,scene.pose,colorReady,value,scene.views,view);
        if(hr!=S_OK)return hr;
        auto& w=*work_;
        report_={};
        w.scene=scene;w.scene.coverage={};w.config=cfg;
        w.scene.color.image=packet_.atlas.color;
        hr=w.alloc->Reset();
        if(hr==S_OK)hr=w.list->Reset(w.alloc.Get(),nullptr);
        if(hr!=S_OK){broken_=true;return drop(hr);}
        hr=w.probe.record(w.list.Get(),w.scene.passes,view);
        const auto closed=w.list->Close();
        if(closed!=S_OK){
            if(hr==S_OK)w.probe.discardUnsubmitted();
            broken_=true;return drop(closed);
        }
        if(hr!=S_OK)return drop(hr==E_PENDING?E_UNEXPECTED:hr);
        ID3D12CommandList* lists[]{w.list.Get()};
        w.running=true;
        w.queue->ExecuteCommandLists(1,lists);
        hr=w.probe.submitted(w.queue.Get());
        if(hr!=S_OK)broken_=true;
        return hr;
    }
public:
    // S_FALSE indicates no available packet, including a rejected or skipped
    // sample. Only the original immutable selection is polled.
    HRESULT pollCoverage(){
        if(broken_)return E_UNEXPECTED;
        if(!coveragePending())return offered_?S_OK:S_FALSE;
        auto& w=*work_;
        auto hr=w.probe.poll(w.scene.passes,report_);
        if(hr==E_PENDING)return hr;
        if(hr!=S_OK){broken_=true;return hr;}
        w.running=false;
        if(w.discard||report_.reason!=rcvr::fg::metadata::coverage::Reason::clear)return drop(S_FALSE);
        w.scene.coverage=report_;
        w.scene.z.eyes=report_.depthEyes;
        w.scene.mv.eyes=report_.motionEyes;
        rcvr::fg::Atlas atlas{};
        hr=w.scene.assemble(w.config,atlas);
        if(hr!=S_OK)return drop(hr==E_PENDING?E_UNEXPECTED:hr);
        publish(atlas);
        return S_OK;
    }
    bool coveragePending()const{return work_&&work_->running;}
    Report lastCoverage()const{return report_;}
#ifdef RCVR_XR_OFFLINE_FIXTURE
    // Synthetic replay packets carry no UE pass tickets and are never a
    // production path. No unprobed offer exists outside this test build.
    HRESULT offer(const rcvr::fg::Atlas& metadata,const rcvr::fg::optics::Frame& camera,
                  ID3D12Fence* colorReady,uint64_t value,const rcvr::fg::metadata::Evidence& evidence){
        if(transport_||!metadata.verifiedMotion||!metadata.hudless)return E_INVALIDARG;
        for(auto stamp:metadata.stamps)if(!camera.stamp.matches(stamp))return E_INVALIDARG;
        PlaneView view{};
        auto hr=pin(metadata.color,camera,colorReady,value,evidence,view);
        if(hr!=S_OK)return hr;
        publish(metadata);return S_OK;
    }
#endif
    bool acquire(VendorPacket& dst)override{
        dst={};
        if(pollCoverage()!=S_OK||!offered_||held_)return false;
        dst=packet_;held_=true;offered_=false;
        return true;
    }
    void release(Stamp stamp)override{
        if(!held_||!stamp.matches(packet_.camera.stamp)){broken_=true;return;}
        retirePair();
    }
    uint64_t retiredSource()const{return retired_;}
    bool failed()const{return broken_;}
    HRESULT discardBefore(uint64_t exclusive){
        if(!wire_||broken_)return E_UNEXPECTED;
        if(held_)return E_PENDING;
        uint64_t ordinal{};
        auto hr=wire_->latest(ordinal);
        if(hr!=S_OK)return hr;
        if(ordinal>=exclusive||ordinal<=retired_)return S_FALSE;
        return skip(ordinal);
    }
    HRESULT skip(uint64_t source){
        if(!device_||!source||broken_)return E_UNEXPECTED;
        if(held_)return E_PENDING;
        if(coveragePending()){
            if(source!=packet_.camera.stamp.source)return E_INVALIDARG;
            work_->discard=true;
            auto hr=pollCoverage();
            return hr==S_FALSE?S_OK:hr;
        }
        if(offered_)return source==packet_.camera.stamp.source?retirePair():E_INVALIDARG;
        rcvr::readout::PlaneView unused{};
        auto hr=lockPlanes(source,unused);
        if(hr!=S_OK)return hr;
        packet_.camera.stamp={generation_,source};
        return retirePair();
    }
    HRESULT close(){
        if(held_)return E_PENDING;
        if(coveragePending()){
            auto hr=skip(packet_.camera.stamp.source);
            if(hr!=S_OK)return hr;
        }
        if(offered_){auto hr=retirePair();if(hr!=S_OK)return hr;}
        auto hr=colors_.retire();
        if(hr==S_OK)hr=planes_.retire();
        if(hr==S_OK){wire_.reset();work_.reset();device_.Reset();token_=0;slot_=0;transport_=false;}
        return hr;
    }
};

// One generation, up to five prepared transports. Coverage work or a
// delayed return fence in one lane must not stall a newer Direct lease.
class FamilyWireRing final : public FamilyVendorInput::Provider {
    using Stamp=rcvr::fg::Stamp;
    static constexpr int count=rcvr::direct::ringSize;
    std::unique_ptr<FamilyPlaneProvider> slots_[count];
    LONG64 session_{},generation_{};
    FamilyPlaneProvider *selected_{},*pinned_{};
    Stamp held_{};
    bool broken_{};
public:
    HRESULT openSlot(ID3D12Device* d,LONG64 session,LONG64 generation,int index,
                     unsigned atlasW,unsigned atlasH,const rcvr::amd::Config& cfg,ID3D12CommandQueue* queue){
        if(!d||session<=0||generation<=0||index<0||index>=count||slots_[index]||broken_||
           (session_&&(session_!=session||generation_!=generation))||cfg.display.width!=2112||
           cfg.display.height!=2376||cfg.colorFormat!=DXGI_FORMAT_R10G10B10A2_UNORM)return E_INVALIDARG;
        std::unique_ptr<FamilyPlaneProvider> lane(new(std::nothrow)FamilyPlaneProvider{});
        if(!lane)return E_OUTOFMEMORY;
        auto id=d->GetAdapterLuid();
        auto hr=lane->openNamed(d,session,generation,index,id,atlasW,atlasH,queue);
        if(hr==S_OK)hr=lane->openColorNamed(session,generation,index,id,2*cfg.display.width,cfg.display.height,cfg.colorFormat);
        if(hr==S_OK)hr=lane->openWire();
        if(hr!=S_OK){lane->close();return hr;}
        slots_[index]=std::move(lane);session_=session;generation_=generation;return S_OK;
    }
    FamilyPlaneProvider* at(int slot)const noexcept{return slot>=0&&slot<count?slots_[slot].get():nullptr;}
    unsigned primed{};
    void prime(const StereoFeed& feed,const rcvr::amd::Config& cfg,XrTime now){
        const auto& d=feed.gpu;
        if(broken_||!feed.family||d.waiting||!d.link||!d.tags||d.disabled||!d.showing||
           d.token!=session_||d.generation!=generation_||now<=0||
           rcvr::direct::load(d.link->token)!=session_||
           rcvr::direct::load(d.link->generation)!=generation_)return;
        const auto sent=rcvr::direct::load(d.link->published);
        if(sent<=0||sent>0x7fffffff)return;
        // At most one new probe. The latest tagged predecessor is a valid
        // candidate when DXGI has published before the marker readback.
        for(auto n=sent;n>0&&n>d.read&&sent-n<2;--n){
            if(!d.familyPose(n))continue;
            auto* lane=at(int((n-1)%count));
            if(lane&&lane!=pinned_&&lane!=selected_&&lane->prime(feed,cfg,now,n)==S_OK)++primed;
            break;
        }
    }
    HRESULT select(const StereoFeed& feed,const rcvr::amd::Config& cfg,XrTime now)override{
        selected_=nullptr;
        if(broken_)return E_FAIL;
        if(pinned_)return E_PENDING;
        const auto& d=feed.gpu;
        if(d.token!=session_||d.generation!=generation_||!d.link||!d.tags||d.disabled||!d.showing||
           !feed.family||d.waiting<=0||d.waiting>0x7fffffff||d.waiting<=d.read||
           rcvr::direct::load(d.link->token)!=session_||rcvr::direct::load(d.link->generation)!=generation_)
            return E_INVALIDARG;
        auto sent=rcvr::direct::load(d.link->published);
        if(sent<d.waiting||sent-d.waiting>=count)return E_INVALIDARG;
        for(auto& slot:slots_)if(slot){
            auto hr=slot->discardBefore(uint64_t(d.waiting));
            if(FAILED(hr)&&hr!=E_PENDING){broken_=true;return hr;}
        }
        auto* candidate=at(int((d.waiting-1)%count));
        if(!candidate)return S_FALSE;
        auto hr=candidate->select(feed,cfg,now);
        if(hr==S_OK)selected_=candidate;
        return hr;
    }
    bool acquire(VendorPacket& dst)override{
        dst={};
        if(broken_||pinned_||!selected_||!selected_->acquire(dst))return false;
        pinned_=selected_;selected_=nullptr;held_=dst.camera.stamp;
        return true;
    }
    void release(Stamp stamp)override{
        if(!pinned_||!stamp.matches(held_)){broken_=true;return;}
        pinned_->release(held_);
        broken_|=pinned_->failed();pinned_=nullptr;held_={};
    }
    HRESULT close(){
        if(pinned_)return E_PENDING;
        selected_=nullptr;
        for(auto& slot:slots_)if(slot){
            auto hr=slot->discardBefore(UINT64_MAX);
            if(FAILED(hr))return hr;
            hr=slot->close();if(hr!=S_OK)return hr;
            slot.reset();
        }
        session_=generation_=0;
        return broken_?E_FAIL:S_OK;
    }
};
}
