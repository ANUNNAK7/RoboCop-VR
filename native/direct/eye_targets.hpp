#pragma once
// Default mode uses only metadata. The explicit D3D12 opt-in also tracks
// submitted lists on a single graphics queue. No descriptor or view lookup.
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <reshade.hpp>
#include <atomic>
#include <cstdio>

namespace rcvr::direct::eyes {
namespace api=reshade::api;
using Usage=api::resource_usage;

using Pin=Microsoft::WRL::ComPtr<ID3D12Resource>;
using WriterPin=Microsoft::WRL::ComPtr<ID3D12CommandQueue>;
struct Snapshot {
    uint64_t serial[2]{},priorSerial[2]{},beforeRequest=0;
    unsigned writes[2]{},count[2]{},events[2]{},streak=0;
    Usage state[2]{};
    bool unique=false,ordered=false,active=false,verified=false;
    static constexpr bool tagged=false;
    // Keep both references on the consumer side until its fence has passed.
    Pin held[2];
    // Non-null requires two-way GPU ordering with the Present queue.
    WriterPin writer;
    Usage submitted[2]{};
    unsigned sampleStreak=0,reason[2]{},writesSubmitted[2]{},eventsSubmitted[2]{},initial[2]{};
    bool allowSample=false;
};

namespace detail {
constexpr unsigned capacity=16;
constexpr uint64_t historyMs=1000;
inline unsigned sizeKey(unsigned w,unsigned h) noexcept {
    return w>=512&&h>=512&&w<=4096&&h<=4096?(w<<16)|h:0;
}
inline int side(const api::resource_desc& d,unsigned size) noexcept {
    using Flags=api::resource_flags;
    if(!size||d.type!=api::resource_type::texture_2d)return -1;
    const unsigned w=size>>16,h=size&65535;
    if(d.texture.format!=api::format::r11g11b10_float||
       d.texture.height!=h||(d.texture.width!=w&&d.texture.width!=w+2)||
       d.texture.depth_or_layers!=1||d.texture.levels!=1||d.texture.samples!=1||
       (d.usage&Usage::render_target)==Usage::undefined||
       (d.usage&Usage::shader_resource_pixel)==Usage::undefined||
       (d.usage&Usage::depth_stencil)!=Usage::undefined||
       (d.flags&(Flags::shared|Flags::shared_nt_handle|Flags::sparse_binding|
                 Flags::cube_compatible))!=Flags::none||
       (d.heap!=api::memory_heap::default_&&d.heap!=api::memory_heap::unknown))return -1;
    return d.texture.width==w?0:1;
}
inline uint64_t bit(uint64_t id) noexcept {
    return uint64_t{1}<<(((id>>4)^(id>>12)^(id>>21))&63);
}
#include "target_probe.hpp"
struct Entry {
    uint64_t id=0,serial=0,created=0;
    unsigned eye=0,writes=0,events=0;
    Usage last{};
};
struct Inventory {
    api::device* owner=nullptr; // identity only
    Entry resources[capacity]{};
    uint64_t serial=0,token=0,beforeRequest=0,prior[2]{},pair[2]{},overflowAt=0;
    unsigned size=0,streak=0;
    bool overflow=false;
    int find(uint64_t id) const noexcept {
        if(id)for(unsigned i=0;i<capacity;++i)if(resources[i].id==id)return int(i);
        return -1;
    }
    uint64_t mask() const noexcept {
        uint64_t bits=0;
        for(const auto& e:resources)if(e.id)bits|=bit(e.id);
        return bits;
    }
    void arm(unsigned newSize) noexcept {
        // Preserve the counter across cancellations and recycled handles.
        const auto lastSerial=serial;
        *this={};size=newSize;serial=lastSerial;
    }
    void prune(uint64_t now) noexcept {
        if(token)return;
        if(overflow&&now-overflowAt>historyMs)overflow=false;
        bool any=false;
        for(auto& e:resources)if(e.id){
            if(now-e.created>historyMs)e={};
            else any=true;
        }
        if(!any&&!overflow)owner=nullptr;
    }
    void init(api::device* dev,uint64_t id,int eye,uint64_t now) noexcept {
        if(!size||!dev||!id||eye<0||eye>1)return;
        prune(now);
        if(owner&&owner!=dev)return;
        owner=dev;
        const int known=find(id);
        if(known>=0){
            auto& e=resources[known];
            if(e.eye==unsigned(eye)){e.created=now;return;}
            e={};
        }
        for(auto& e:resources)if(!e.id){
            e={id,++serial,now,unsigned(eye)};
            return;
        }
        overflow=true;overflowAt=now;
    }
    void destroy(api::device* dev,uint64_t id) noexcept {
        if(!dev||owner!=dev)return;
        const int i=find(id);
        if(i>=0)resources[i]={};
    }
    void request(api::device* dev,unsigned requestedSize,uint64_t session,uint64_t now) noexcept {
        if(!dev||!session||!requestedSize){arm(requestedSize);return;}
        if(token&&owner==dev&&size==requestedSize&&session==token)return;
        if(token||size!=requestedSize||owner!=dev)arm(requestedSize);
        prune(now);
        owner=dev;token=session;beforeRequest=serial;
        for(const auto& e:resources)if(e.id&&e.serial>prior[e.eye])prior[e.eye]=e.serial;
    }
    void barrier(uint64_t id,Usage before,Usage after) noexcept {
        if(!token)return;
        const int i=find(id);
        if(i<0)return;
        auto& e=resources[i];
        ++e.events;e.last=after;
        if(before==Usage::render_target||before==Usage::copy_dest||before==Usage::resolve_dest)
            ++e.writes;
    }
    Snapshot inspect() noexcept {
        Snapshot out;
        out.beforeRequest=beforeRequest;
        out.priorSerial[0]=prior[0];out.priorSerial[1]=prior[1];
        if(!token)return out;
        for(auto& e:resources)if(e.id){
            const auto eye=e.eye;
            out.count[eye]++;
            out.events[eye]+=e.events;out.writes[eye]+=e.writes;
            if(e.serial>out.serial[eye]){out.serial[eye]=e.serial;out.state[eye]=e.last;}
            e.events=e.writes=0;e.last={};
        }
        out.unique=!overflow&&out.count[0]==1&&out.count[1]==1;
        out.ordered=out.unique;
        out.active=out.ordered&&out.writes[0]&&out.writes[1];
        if(!out.active||pair[0]!=out.serial[0]||pair[1]!=out.serial[1])streak=0;
        pair[0]=out.serial[0];pair[1]=out.serial[1];
        if(out.active&&streak<1000000)++streak;
        out.streak=streak;out.verified=streak>=3;
        return out;
    }
};

// An initially live D3D12 pointer is available only in init_resource.
// Share an ownership record under the lock, not the underlying COM calls.
using Lease=std::shared_ptr<Pin>;
struct Retired {
    Lease pins[capacity];
    WriterPin writer;
};
struct Ticket {
    uint64_t id=0,serial=0;
};
struct Transition {
    uint64_t serial=0;
    Usage first{},last{};
    unsigned writes=0,events=0;
    bool broken=false;
    bool differentQueue=false;
    void append(const Transition& rhs) noexcept {
        if(!rhs.serial)return;
        if(!serial){*this=rhs;return;}
        broken|=rhs.broken||rhs.serial!=serial||last!=rhs.first;
        last=rhs.last;events+=rhs.events;writes+=rhs.writes;
    }
};
constexpr unsigned maxLists=32,maxQuiet=12;
struct Recording {
    api::command_list* key=nullptr;
    Transition steps[capacity]{};
};
inline bool pixel(Usage usage) noexcept {
    return usage==Usage::shader_resource_pixel||usage==Usage::shader_resource;
}
inline uint64_t listBit(api::command_list* cmd) noexcept {return bit(reinterpret_cast<uintptr_t>(cmd));}
struct Capture {
    api::command_queue* queue=nullptr;
    uint64_t presentId=0,lastWriter=0;
    WriterPin writer;
    unsigned blank=0;
    Lease pins[capacity];
    unsigned quiet[capacity]{},streak=0;
    Transition submitted[capacity]{};
    Recording lists[maxLists]{};
    bool exhausted=false;
    uint64_t listMask=0,serial[2]{};
    void retire(unsigned i,Retired& retired) noexcept {
        if(pins[i])retired.pins[i]=std::move(pins[i]);
        quiet[i]=0;submitted[i]={};
    }
    void invalidate(Retired& retired) noexcept {
        if(writer)retired.writer.Attach(writer.Detach());
        lastWriter=0;blank=0;streak=0;exhausted=false;listMask=0;serial[0]=serial[1]=0;
        for(auto& step:submitted)step={};
        for(auto& list:lists)if(list.key)list={};
    }
    void reset(Retired& retired) noexcept {
        invalidate(retired);
        for(unsigned i=0;i<capacity;++i)retire(i,retired);
        presentId=0;queue=nullptr;
    }
    void record(api::command_list* cmd,unsigned i,uint64_t lifetime,Usage old,Usage next) noexcept {
        if(!queue||!pins[i]||!cmd)return;
        Recording* slot=nullptr;
        for(auto& list:lists){
            if(list.key==cmd){slot=&list;break;}
            if(!slot&&!list.key)slot=&list;
        }
        if(!slot){exhausted=true;return;}
        slot->key=cmd;listMask|=listBit(cmd);
        const bool write=old==Usage::render_target||old==Usage::copy_dest||old==Usage::resolve_dest;
        slot->steps[i].append({lifetime,old,next,unsigned(write),1,false});
    }
    void remove(api::command_list* cmd) noexcept {
        listMask=0;
        for(auto& list:lists)if(list.key){
            if(list.key==cmd)list={};
            else listMask|=listBit(list.key);
        }
    }
    void finish(WriterPin& live,api::command_list* cmd,const Inventory& inventory) noexcept {
        const auto id=live.Get();
        for(const auto& list:lists)if(list.key==cmd){
            for(unsigned i=0;i<capacity;++i){
                const auto& t=list.steps[i];
                if(!t.serial||inventory.resources[i].serial!=t.serial)continue;
                if(!writer&&id)writer.Attach(live.Detach());
                submitted[i].append(t);
                if(!id||writer.Get()!=id)submitted[i].differentQueue=true;
            }
            return;
        }
    }
    void inspect(const Inventory& inventory,Snapshot& s,Retired& retired,Lease* ready) noexcept {
        if(!queue)return;
        const auto writerId=reinterpret_cast<uint64_t>(writer.Get());
        if(writer)retired.writer.Attach(writer.Detach());
        bool good=s.ordered&&!exhausted;
        unsigned both=0,pinned=0,indices[2]{};
        for(unsigned i=0;i<capacity;++i){
            const auto sent=submitted[i];submitted[i]={};
            if(!pins[i])continue;
            const auto& e=inventory.resources[i];
            // A pause can stop eye writes for minutes without destroying the
            // render targets. We can only obtain a pin in init_resource.
            // Keep at most one dormant candidate per eye until replacement.
            if(sent.writes)quiet[i]=0;
            else if(quiet[i]<maxQuiet)++quiet[i];
            const bool replaced=s.count[e.eye]>1&&(e.serial!=s.serial[e.eye]||s.writes[e.eye]);
            if(!e.id||(quiet[i]>=maxQuiet&&(inventory.overflow||replaced))){
                retire(i,retired);
                continue;
            }
            const auto k=e.eye;
            pinned|=1u<<k;
            s.submitted[k]=sent.last;
            s.writesSubmitted[k]=sent.writes;s.eventsSubmitted[k]=sent.events;s.initial[k]=unsigned(sent.first);
            s.reason[k]=(sent.serial!=e.serial?1u:0u)|(!sent.writes?2u:0u)|(sent.broken?4u:0u)|
                (!pixel(sent.last)?8u:0u)|(sent.differentQueue?16u:0u)|(exhausted?32u:0u);
            if(s.reason[k])continue;
            both|=1u<<k;indices[k]=i;
        }
        const bool same=serial[0]==s.serial[0]&&serial[1]==s.serial[1];
        // A faster desktop can present between poses even during warmup.
        // Count consecutive eye submissions, never empty desktop Presents.
        // Any partial or invalid pair below still resets verification.
        // During a 72 Hz sample a suppressed main view can issue more
        // than eight empty Presents. Retain the identity check only.
        // No texture is ever sampled or forwarded on this path. The
        // separate 64/92 ms timeout still applies to the live pair.
        if(good&&same&&pinned==3&&streak&&blank<64&&!writerId&&
           !s.events[0]&&!s.events[1]&&!s.eventsSubmitted[0]&&!s.eventsSubmitted[1]){
            ++blank;
            s.sampleStreak=streak;
            return;
        }
        blank=0;
        good=good&&writerId&&presentId;
        if(!good||both!=3||!same||lastWriter!=writerId)streak=0;
        lastWriter=writerId;
        serial[0]=s.serial[0];serial[1]=s.serial[1];
        if(good&&both==3&&streak<1000000)++streak;
        s.sampleStreak=streak;
        if(streak<3)return;
        ready[0]=pins[indices[0]];ready[1]=pins[indices[1]];
        if(writerId!=presentId)s.writer.Attach(retired.writer.Detach());
    }
};
inline SRWLOCK gate=SRWLOCK_INIT;
struct Guard {
    Guard(){AcquireSRWLockExclusive(&gate);}
    ~Guard(){ReleaseSRWLockExclusive(&gate);}
    Guard(const Guard&)=delete;
};
inline Inventory db;
inline Capture gpu;
inline std::atomic<api::device*> device{nullptr};
inline std::atomic<unsigned> dimensions{0};
inline std::atomic<uint64_t> mask{0},listMask{0};
inline std::atomic<bool> sampling{false};
inline unsigned frame=0,reported=0,lastLog=0,armedSize=0;
inline bool tracing=false;
inline void clear(unsigned size,Retired& retired) noexcept {
    device.store(nullptr);dimensions.store(size);mask.store(0);listMask.store(0);
    inspectAuxiliary=false;auxiliaryMask=0;auxiliary={};
    gpu.reset(retired);db.arm(size);frame=reported=lastLog=0;
}
inline void init(api::device* dev,const api::resource_desc& desc,
                 const api::subresource_data*,Usage,api::resource obj) noexcept {
    const unsigned size=dimensions.load();
    if(dev&&obj.handle&&inspectAuxiliary.load(std::memory_order_relaxed)){
        const auto kind=TargetProbe::category(desc,size);
        if(kind){
            Guard lock;
            if(device.load()==dev&&inspectAuxiliary&&db.size==size){
                auxiliary.init(obj.handle,desc,kind);
                auxiliaryMask.fetch_or(bit(obj.handle));
            }
        }
    }
    const int role=side(desc,size);
    if(!dev||!obj.handle||role<0)return;
    Ticket ticket;
    {
        Guard lock;
        if(db.size!=size)return;
        const int known=db.find(obj.handle);
        db.init(dev,obj.handle,role,GetTickCount64());
        mask.store(db.mask());
        if(!gpu.queue||!db.token||device.load()!=dev||db.owner!=dev||db.overflow||known>=0)return;
        const int i=db.find(obj.handle);
        if(i<0||db.resources[i].serial<=db.beforeRequest)return;
        ticket={obj.handle,db.resources[i].serial};
    }
    // A cached ID is insufficient to acquire a reference. Only this live
    // callback on the already selected D3D12 device can enter this branch.
    Lease pin;
    try{pin=std::make_shared<Pin>(reinterpret_cast<ID3D12Resource*>(obj.handle));}
    catch(...){return;}
    Guard lock;
    const int i=db.find(ticket.id);
    if(gpu.queue&&device.load()==dev&&i>=0&&db.resources[i].serial==ticket.serial&&!gpu.pins[i])
        gpu.pins[i]=std::move(pin);
}
inline void destroy(api::device* dev,api::resource obj) noexcept {
    if(inspectAuxiliary.load(std::memory_order_relaxed)&&(auxiliaryMask.load()&bit(obj.handle))){
        Guard lock;if(device.load()==dev&&inspectAuxiliary)auxiliary.remove(obj.handle);
    }
    if(!dev||!obj.handle||!(mask.load()&bit(obj.handle)))return;
    Retired retired;
    Guard lock;
    if(dev!=db.owner)return;
    const int i=db.find(obj.handle);
    if(i>=0)gpu.retire(unsigned(i),retired);
    db.destroy(dev,obj.handle);mask.store(db.mask());
}
inline void destroyDevice(api::device* dev) noexcept {
    Retired retired;
    Guard lock;
    if(db.owner==dev)clear(armedSize,retired);
}
inline void barrier(api::command_list* cmd,uint32_t count,const api::resource* obj,
                    const Usage* before,const Usage* after) noexcept {
    if(!device.load()||!obj||!before||!after)return;
    if(inspectAuxiliary.load(std::memory_order_relaxed)){
        const auto bits=auxiliaryMask.load();
        for(unsigned j=0;j<count;++j)if(obj[j].handle&&(bits&bit(obj[j].handle))){
            Guard lock;
            if(inspectAuxiliary)auxiliary.observe(obj[j].handle,after[j],cmd);
        }
    }
    const auto maybe=mask.load();
    if(!maybe)return;
    for(unsigned j=0;j<count;++j){
        if(!obj[j].handle||!(maybe&bit(obj[j].handle)))continue;
        Guard lock;
        db.barrier(obj[j].handle,before[j],after[j]);
        if(!gpu.queue)continue;
        const int i=db.find(obj[j].handle);
        if(i<0)continue;
        if(inspectAuxiliary&&(before[j]==Usage::render_target||before[j]==Usage::copy_dest||before[j]==Usage::resolve_dest))
            auxiliary.closeEye(cmd,db.resources[i].eye);
        gpu.record(cmd,unsigned(i),db.resources[i].serial,before[j],after[j]);
        listMask.store(gpu.listMask);
    }
}
inline void resetList(api::command_list* cmd) noexcept {
    if(inspectAuxiliary.load(std::memory_order_relaxed)){
        Guard lock;if(inspectAuxiliary)auxiliary.resetList(cmd);
    }
    if(!(listMask.load()&listBit(cmd)))return;
    Guard lock;
    gpu.remove(cmd);listMask.store(gpu.listMask);
}
inline void finish(api::command_queue* q,api::command_list* cmd) noexcept {
    if(inspectAuxiliary.load(std::memory_order_relaxed)){
        Guard lock;if(inspectAuxiliary)auxiliary.submit(q,cmd);
    }
    if(!(listMask.load()&listBit(cmd)))return;
    WriterPin live;
    // Acquire only inside the live queue callback. No SDK calls while
    // locked and no conversions back from cached numeric identities.
    if(q&&q->get_device()==device.load()&&unsigned(q->get_type()&api::command_queue_type::graphics)){
        auto* raw=reinterpret_cast<ID3D12CommandQueue*>(q->get_native());
        if(raw&&raw->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_DIRECT)live=raw;
    }
    Guard lock;
    gpu.finish(live,cmd,db);
}
inline void report(const Snapshot& s,unsigned w,unsigned h,unsigned tick) noexcept {
    char text[640];
    std::snprintf(text,sizeof(text),
        "RCVR eyes %s %ux%u tick=%u before=%llu prior=%llu/%llu count=%u/%u serial=%llu/%llu events=%u/%u writes=%u/%u state=%x/%x streak=%u ordered=%d verified=%d submitted=%x/%x sampleStreak=%u allowSample=%d first=%x/%x steps=%u/%u submittedWrites=%u/%u reject=%x/%x",
        sampling.load()?"D3D12":"metadata",w,h,tick,static_cast<unsigned long long>(s.beforeRequest),
        static_cast<unsigned long long>(s.priorSerial[0]),static_cast<unsigned long long>(s.priorSerial[1]),
        s.count[0],s.count[1],static_cast<unsigned long long>(s.serial[0]),
        static_cast<unsigned long long>(s.serial[1]),s.events[0],s.events[1],
        s.writes[0],s.writes[1],unsigned(s.state[0]),unsigned(s.state[1]),
        s.streak,int(s.ordered),int(s.verified),unsigned(s.submitted[0]),unsigned(s.submitted[1]),
        s.sampleStreak,int(s.allowSample),
        s.initial[0],s.initial[1],s.eventsSubmitted[0],s.eventsSubmitted[1],s.writesSubmitted[0],s.writesSubmitted[1],
        s.reason[0],s.reason[1]);
    reshade::log::message(reshade::log::level::info,text);
}
}

inline void cancel() noexcept {
    detail::Retired retired;
    detail::Guard lock;detail::clear(detail::armedSize,retired);
}
inline void resized() noexcept {
    // ResizeBuffers invalidates the desktop image, not independent UE
    // targets. Drop pending work and require three new verified pairs.
    // present() still clears all pins on queue/device/session/size change.
    detail::Retired retired;
    detail::Guard lock;
    detail::gpu.invalidate(retired);
    detail::listMask.store(0);
    (void)detail::db.inspect();
    detail::db.streak=0;
}
inline void start(bool barriers=false,unsigned w=1824,unsigned h=2000,bool sample=false){
    using E=reshade::addon_event;
    {
        detail::Retired retired;
        detail::Guard lock;
        detail::armedSize=sample?0:detail::sizeKey(w,h);
        detail::clear(detail::armedSize,retired);
        detail::tracing=barriers;
        detail::sampling.store(sample&&barriers);
    }
    reshade::register_event<E::init_resource>(detail::init);
    reshade::register_event<E::destroy_resource>(detail::destroy);
    reshade::register_event<E::destroy_device>(detail::destroyDevice);
    if(barriers)reshade::register_event<E::barrier>(detail::barrier);
    if(detail::sampling.load()){
        reshade::register_event<E::reset_command_list>(detail::resetList);
        reshade::register_event<E::destroy_command_list>(detail::resetList);
        reshade::register_event<E::finish_execute_command_list>(detail::finish);
    }
}
inline void stop(){
    using E=reshade::addon_event;
    if(detail::sampling.exchange(false)){
        reshade::unregister_event<E::finish_execute_command_list>(detail::finish);
        reshade::unregister_event<E::destroy_command_list>(detail::resetList);
        reshade::unregister_event<E::reset_command_list>(detail::resetList);
    }
    if(detail::tracing)reshade::unregister_event<E::barrier>(detail::barrier);
    reshade::unregister_event<E::destroy_device>(detail::destroyDevice);
    reshade::unregister_event<E::destroy_resource>(detail::destroy);
    reshade::unregister_event<E::init_resource>(detail::init);
    detail::Retired retired;
    detail::Guard lock;detail::armedSize=0;detail::clear(0,retired);
}
inline Snapshot present(api::device* dev,unsigned w,unsigned h,uint64_t session,
                        api::command_queue* queue=nullptr,bool inspect=false) noexcept {
    using namespace detail;
    const unsigned size=sizeKey(w,h);
    if(!session||!dev||!size){cancel();return {};}
    if(!sampling.load())queue=nullptr;
    else if(!queue||queue->get_device()!=dev||dev->get_api()!=api::device_api::d3d12||
            unsigned(queue->get_type()&api::command_queue_type::graphics)==0){
        cancel();return {};
    }
    const uint64_t presentId=queue?queue->get_native():0;
    Snapshot out;
    bool emit=false;unsigned tick=0;
    std::unique_ptr<TargetProbe> captured;
    Retired retired;
    Lease ready[2];
    {
        Guard lock;
        if(device.load()!=dev||session!=db.token||db.size!=size||gpu.queue!=queue||gpu.presentId!=presentId){
            if(gpu.queue||queue)clear(0,retired);
            db.request(dev,size,session,GetTickCount64());
            gpu.queue=queue;gpu.presentId=presentId;
            inspectAuxiliary=inspect&&queue;
            dimensions.store(size);mask.store(db.mask());device.store(dev);
            frame=reported=lastLog=0;
        }
        tick=++frame;
        if(tick==96&&inspectAuxiliary.exchange(false))captured.reset(new(std::nothrow) TargetProbe(auxiliary));
        if(inspectAuxiliary)auxiliary.present();
        out=db.inspect();
        if(gpu.queue)gpu.inspect(db,out,retired,ready);
        const unsigned status=out.count[0]+32*out.count[1]+1024*out.ordered+
            2048*(gpu.queue?out.sampleStreak>=3:out.verified)+4096*(out.sampleStreak>=3);
        emit=tick==1||tick-lastLog>=120||(status!=reported&&tick-lastLog>=5);
        if(emit){reported=status;lastLog=tick;}
    }
    if(ready[0]&&ready[1]){
        out.held[0]=*ready[0];out.held[1]=*ready[1];
        out.allowSample=out.held[0]&&out.held[1];
    }
    if(captured)captured->report(w,h);
    if(emit)detail::report(out,w,h,tick);
    return out;
}
}
