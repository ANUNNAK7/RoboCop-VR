// Optional RCVR producer. Use only ReShade's confirmed, native pre-command
// callbacks, never the public post-barrier event to copy a game resource.
namespace pack {
namespace fc=color::fc;
namespace md=rcvr::fg::metadata;
namespace dr=rcvr::direct;
Reg indexReg{};
enum Plane:unsigned {depth,motion,pre,post,planes};
struct Identity {Id generation{};ID3D12Resource* resource{};} swap[8]{};
struct Bundle {
    pp::Ticket z{},mv{};fc::Prediction predicted{};
    Id token{},waitList{},postGen{};unsigned depths{};
    ID3D12Resource* target{};bool ambiguous{};
} batch[dr::ringSize];
struct Item {
    Id list{},queue{}; ID3D12GraphicsCommandList* raw{};
    bool done{};
};
struct Lane {
    rcvr::readout::PrivatePlanes zm;
    rcvr::readout::PrivateColor rgb;
    host::VendorWire info;
    host::DirectVendorFrame packet{};
    uint64_t source{};
    Item item[3]{};
    bool announced{},sealed{},bad{},aborted{},sentZ{},sentC{},usedZ{},usedC{};
    bool pending()const{return source&&!announced;}
    void clear(){
        source=0;packet={};
        for(auto& i:item)i={};
        announced=sealed=bad=aborted=sentZ=sentC=usedZ=usedC=false;
    }
    void drop(){
        if(!pending())return;
        if(usedC&&sentC&&rgb.dropUnannounced()==S_OK)usedC=false;
        if(usedZ&&zm.dropUnannounced()==S_OK)usedZ=false;
        if(!usedZ&&!usedC)clear();
    }
};
struct Source {
    LONG64 token{},gen{};
    dr::Link* link{};
    dr::FamilyTags* tags{};
    Id device{};
    unsigned opened{},published{},rejected{},busy{},probes{};
    Lane lanes[dr::ringSize];
    ~Source(){
        if(tags)UnmapViewOfFile(tags);
        if(link)UnmapViewOfFile(link);
    }
    bool valid()const{
        return link&&tags&&dr::load(link->token)==token&&dr::load(link->generation)==gen&&
            dr::load(tags->generation)==gen&&dr::load(link->eyeRequest)&dr::requestVendorPlanes&&
            link->width==4224&&link->height==2376&&link->format==24;
    }
};
// Never destroy pending COM objects in DllMain.
Source* src{};
bool wanted{};
int recording=-1;
int slot(){return recording;}
void logState(const char* label,HRESULT hr=S_OK){
    char line[256];
    std::snprintf(line,sizeof(line),"RCVR_FG %s hr=%08lx checks=%u sent=%u reject=%u busy=%u",label,
        (unsigned long)hr,src?src->probes:0,src?src->published:0,src?src->rejected:0,src?src->busy:0);
    log::message(log::level::info,line);
}
struct Request {
    ID3D12Resource* resource{}; unsigned n{};DXGI_FORMAT fmt{};D3D12_RESOURCE_STATES state{};
    Id ordinal{};
    void stage(Cmd*,unsigned i,Id,ID3D12Resource* r,DXGI_FORMAT f,D3D12_RESOURCE_STATES before,unsigned){
        if(!r||i%planes==post)return;
        n=i;resource=r;fmt=f;state=before;ordinal=frame.source;
    }
    void submit(Cmd* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade){
        if(!resource)return;
        Lock hold;
        if(!armed||!src||slot()!=int(n/planes)||ordinal!=frame.source)return;
        auto& lane=src->lanes[n/planes];auto& row=lane.item[n%planes];
        if(row.list||lane.bad||lane.source!=ordinal){lane.bad=true;return;}
        auto* d=reinterpret_cast<ID3D12Device*>(c->get_device()->get_native());
        const bool colorCopy=n%planes==pre;
        HRESULT hr=colorCopy?lane.rgb.record(raw,ordinal,resource,state,facade,d,fmt):
            lane.zm.record(raw,ordinal,resource,state,fmt,facade,d);
        if(hr!=S_OK){lane.bad=true;if(src->probes<8)logState("record",hr);return;}
        row.list=id(c);row.raw=raw;
        if(colorCopy)lane.usedC=true;else lane.usedZ=true;
    }
};
#include "snapshot_boundary.inl"
void submitted(Q* q,Cmd* c){
    if(!src||!c||!q)return;
    for(auto& lane:src->lanes)if(lane.pending()){
        bool signal=false;
        for(unsigned k=0;k<3;++k){
            auto& e=lane.item[k];
            if(e.list!=id(c))continue;
            if(e.done){lane.bad=true;continue;}
            auto* queue=reinterpret_cast<ID3D12CommandQueue*>(q->get_native());
            if(k==pre){
                auto hr=lane.rgb.submitted(queue,e.raw);
                if(hr!=S_OK)lane.bad=true;else lane.sentC=true;
            }else if(!signal){
                signal=true;
                auto hr=lane.zm.submitted(queue,e.raw);
                if(hr==S_OK)lane.sentZ=true;else if(hr!=S_FALSE)lane.bad=true;
            }
            e.queue=id(q);e.done=true;
        }
    }
}
void closed(Cmd* c){
    if(!src||!c)return;
    for(auto& lane:src->lanes)if(lane.pending()){
        for(unsigned k=0;k<3;++k){
            auto& e=lane.item[k];if(e.list!=id(c))continue;
            if(!e.done){
                lane.bad=true;
                if(k==pre){
                    if(lane.rgb.discardUnsubmitted(e.raw)==S_OK)lane.usedC=false;
                }else lane.zm.discardUnsubmitted(e.raw);
            }
            e.list=0;
        }
    }
}
void verify(const pp::Selection& scene,const fc::Report& r,const md::CameraPair* pair,const md::world::Sample (&world)[2]){
    const int i=slot();recording=-1;
    if(i<0||!src)return;
    auto& a=batch[i];auto& l=src->lanes[i];a.target=nullptr;
    auto q=l.item[pre].queue;
    bool match=pair&&!l.bad&&l.sentC&&l.sentZ&&!a.ambiguous&&r.matches(a.predicted)&&a.z.same(scene.z)&&
        a.mv.same(scene.mv)&&a.postGen==r.resource&&a.token==r.resource&&q&&q==scene.queue&&
        q==l.item[depth].queue&&q==l.item[motion].queue;
    if(match){
        host::DirectVendorFrame::Copies evidence{a.z,a.mv,a.predicted,q,a.postGen,true,false,true,true};
        // Actual inter-pose interval is computed by the host from its history.
        match=host::DirectVendorFrame::seal(src->token,scene,*pair,world,evidence,r,1000.f/72.f,scene.reset,l.packet);
    }
    l.sealed=match;l.aborted=!match;
    if(!match){
        ++src->rejected;
        if(src->rejected<=5){
            char msg[256];std::snprintf(msg,sizeof(msg),"RCVR_FG rejected seq=%llu camera=%u z=%u v=%u rgb=%u post=%u bad=%u status=%u",
                l.source,unsigned(!!pair),unsigned(a.z.same(scene.z)),unsigned(a.mv.same(scene.mv)),unsigned(r.matches(a.predicted)),
                unsigned(a.postGen==r.resource),unsigned(l.bad),unsigned(r.status));
            log::message(log::level::info,msg);
        }
    }
}
void flush(){
    if(!src)return;
    auto last=dr::load(src->link->published);
    for(unsigned k=0;k<dr::ringSize;++k){
        auto& l=src->lanes[k];if(!l.pending())continue;
        if(l.aborted||l.bad||last>=LONG64(l.source)+dr::ringSize){
            l.aborted=true;
            if(l.sealed||slot()!=int(k))l.drop();
            continue;
        }
        if(!l.sealed||last<LONG64(l.source)||!src->valid())continue;
        const auto low=dr::familyCode(dr::load(src->tags->word[k]),l.source);
        auto pose=dr::poseCode(dr::load(src->tags->pose[k]),l.source,low);
        if(!pose||l.zm.poll()!=S_OK||l.rgb.poll()!=S_OK)continue;
        auto hr=l.info.publish(l.packet,pose);
        if(hr==S_OK){
            l.announced=true;
            if(++src->published<=2||src->published%240==0)logState("sent");
        }else if(hr!=E_PENDING){l.aborted=true;logState("wire",hr);}
    }
}
template<class T>T* mapping(const std::wstring& key){
    HANDLE h=OpenFileMappingW(FILE_MAP_WRITE,FALSE,key.c_str());if(!h)return nullptr;
    auto* p=static_cast<T*>(MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(T)));CloseHandle(h);return p;
}
bool ub{};
static ULONGLONG retry{};
void pump(Q* q){
    if(!reg||!indexReg||!q)return;
    {
        Lock hold;
        if(src){
            if(src->device!=id(q->get_device()))return;
            wanted=src->valid();
            if(wanted)flush();
            return;
        }
        if(GetTickCount64()<retry)return;
        retry=GetTickCount64()+400;
    }
    std::unique_ptr<Source> s(new(std::nothrow)Source{});if(!s)return;
    s->link=mapping<dr::Link>(dr::channel(GetCurrentProcessId()));
    if(!s->link||!(dr::load(s->link->eyeRequest)&dr::requestVendorPlanes))return;
    s->token=dr::load(s->link->token);s->gen=dr::load(s->link->generation);
    if(!s->token||!s->gen)return;
    s->tags=mapping<dr::FamilyTags>(dr::name(s->token,s->gen,dr::familyTagsIndex));
    if(!s->valid())return;
    auto* d=reinterpret_cast<ID3D12Device*>(q->get_device()->get_native());
    s->device=id(q->get_device());
    if(!d)return;
    auto luid=d->GetAdapterLuid();
    if(std::memcmp(&luid,&s->link->luid,sizeof(luid)))return;
    for(int k=0;k<dr::ringSize;++k){
        auto& l=s->lanes[k];
        auto hr=l.zm.init(d,ub?4224:2824,ub?2376:1588);
        if(hr==S_OK)hr=l.rgb.init(d,s->gen,4224,2376,DXGI_FORMAT_R10G10B10A2_UNORM);
        if(hr==S_OK)hr=l.zm.shareNamed(s->token,s->gen,k);
        if(hr==S_OK)hr=l.rgb.shareNamed(s->token,s->gen,k);
        if(hr==S_OK)hr=l.info.open(s->token,s->gen,k,true);
        if(hr!=S_OK){logState("open",hr);retry=GetTickCount64()+10000;return;}
        ++s->opened;
    }
    Lock hold;
    if(!src&&s->valid()){src=s.release();wanted=true;logState("open");}
}
// Present handlers can run in either order. The Direct writer commits the
// ordinal during Present, so resolve the next ordinal at finish_present.
struct PendingScene {
    Id device{},chain{},serial{},at{};
    Candidate candidate{};
} pendingScene;
void defer(const DeviceTrace& t,const Candidate& detected){
    if(src&&t.key==src->device)pendingScene={t.key,t.chain,t.chainSerial,t.frame,detected};
}
void begin(const DeviceTrace& t,const Candidate& detected){
    if(!src||!src->valid()||src->device!=t.key||detected.atlasWidth!=(ub?4224:2824)||
       detected.atlasHeight!=(ub?2376:1588)||detected.width!=(ub?2112:1409)||detected.height!=(ub?2376:1585))return;
    // The final source ordinal is checked again after Direct's Present.
    auto next=dr::load(src->link->published)+1;
    if(next<=0||next>0x7fffffff)return;
    dev=t.key;chain=t.chain;hint=detected;
    const auto k=int((next-1)%dr::ringSize);
    auto& l=src->lanes[k];
    if(l.announced&&l.zm.reusable()&&l.rgb.reusable())l.clear();
    if(l.source){if(++src->busy%300==0)logState("busy");return;}
    frame={t.deviceSerial,t.chainSerial,uint64_t(src->gen),uint64_t(next),t.frame};
    if(filter.begin(frame,hint)!=pp::Result::ok)return;
    batch[k]={};recording=k;l.source=frame.source;++src->probes;
    color::begin();armed=true;
}
void after(Q* q,api::swapchain* sc){
    Lock hold;
    if(!src||!src->valid()||!q||!sc||id(q->get_device())!=src->device)return;
    flush();
    if(armed||!pendingScene.device||id(sc)!=pendingScene.chain)return;
    const auto pending=pendingScene;pendingScene={};
    auto* t=devices.find(pending.device);
    if(t&&t->active&&t->chain==pending.chain&&t->chainSerial==pending.serial&&t->frame==pending.at)
        begin(*t,pending.candidate);
}
void enable(HMODULE runtime){
    wchar_t file[1024]{};auto n=GetModuleFileNameW(nullptr,file,1024);if(!n||n>=1024)return;
    auto* name=std::wcsrchr(file,L'\\');if(!name)return;
    ub=!_wcsicmp(name+1,L"RoboCopUnfinishedBusiness-Win64-Shipping.exe");
    if(!ub&&_wcsicmp(name+1,L"RoboCop-Win64-Shipping.exe"))return;
    auto fn=reinterpret_cast<Reg>(GetProcAddress(runtime,"RCVRRegisterLegacy40"));
    if(fn&&fn(indexed,TRUE))indexReg=fn;
    reshade::register_event<reshade::addon_event::finish_present>(after);
}
void disable(){
    if(indexReg)indexReg(indexed,FALSE);
    reshade::unregister_event<reshade::addon_event::finish_present>(after);
}
}
