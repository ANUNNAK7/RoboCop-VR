// Three adjacent QA frames only. Revalidate exact resource generations,
// recording incarnations and actual queue order before accepting the set.
// Never expose any of these CPU readbacks to live rendering.
namespace pack {
namespace fc=color::fc;
Reg indexReg{};
enum Phase { empty,recording,recorded,signalling,inFlight,exporting,done,failed };
struct Sample {
    rcvr::readout::Capture capture;
    std::atomic<int> state{empty};
    std::atomic<Id> list{};
    std::atomic<bool> reset{},replayed{};
    unsigned at{},to{};
    Id serial{};
};

enum Plane : unsigned { depth, motion, pre, post, planes };
constexpr unsigned count=3,total=planes*count;
constexpr const char* names[planes]={"zlast","mv","pre","post"};
Sample samples[total];
const wchar_t* game{};
// Learn identity from previous real 0->RT events. D3D12 records in
// parallel: a transition on a separate list can be recorded AFTER the
// UI list, even though its execution precedes it. Never reuse its state.
struct Identity { Id generation{}; ID3D12Resource* resource{}; };
Identity swap[8]{};
constexpr unsigned first=7;
int slot(){return frame.source>=first&&frame.source<first+count?int(frame.source-first):-1;}
struct Bundle {
    pp::Ticket z{},mv{};
    fc::Prediction predicted{};
    Id token{},waitList{},owner{},postGen{};
    unsigned depths{};
    // Only the allocation observed during the matching present -> RT
    // transition. The handle is never dereferenced after a frame/reset.
    ID3D12Resource* target{};
    bool ambiguous{};
} batch[count];
static void note(const char* label,unsigned index,HRESULT result=S_OK){
    auto& s=samples[index];
    char msg[256];
    std::snprintf(msg,sizeof(msg),"RCVR_READ %s plane=%s sample=%u frame=%u serial=%llu to=%x hr=%08x",
        label,names[index%planes],index/planes,s.at,s.serial,s.to,unsigned(result));
    log::message(log::level::info,msg);
}

struct Request {
    ID3D12Resource* src{};unsigned index{};
    DXGI_FORMAT fmt{};D3D12_RESOURCE_STATES state{};
    void stage(Cmd* c,unsigned i,Id serial,ID3D12Resource* source,DXGI_FORMAT format,
               D3D12_RESOURCE_STATES before,unsigned after){
        auto& dst=samples[i];
        if(dst.state!=empty||!source)return;
        dst.at=frame.at;dst.to=after;dst.serial=serial;
        dst.list=id(c);dst.state=recording;
        src=source;fmt=format;index=i;state=before;
    }
    void submit(Cmd* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade){
        if(!src)return;
        auto& dst=samples[index];
        auto hr=dst.capture.record(raw,src,state,fmt,facade,
            reinterpret_cast<ID3D12Device*>(c->get_device()->get_native()));
        dst.state=hr==S_OK?recorded:failed;
        note("record",index,hr);
    }
};
#include "snapshot_boundary.inl"
void verify(const pp::Selection& scene,const fc::Report& r){
    int i=slot();if(i<0||!indexReg)return;
    auto& a=batch[i];
    const bool match=!a.ambiguous&&r.matches(a.predicted)&&a.z.same(scene.z)&&a.mv.same(scene.mv)&&
        a.postGen==r.resource&&a.token==r.resource&&samples[i*planes+pre].state>=inFlight&&samples[i*planes+pre].state!=failed;
    a.target=nullptr;
    char line[256];
    std::snprintf(line,sizeof(line),"RCVR_SET f=%u sample=%d z=%u mv=%u pre=%u post=%u prior=%u match=%u",
        frame.at,i,unsigned(a.z.same(scene.z)),unsigned(a.mv.same(scene.mv)),unsigned(r.matches(a.predicted)),
        unsigned(a.postGen==r.resource),unsigned(!!a.predicted.priorQueue),unsigned(match));
    log::message(log::level::info,line);
}
void submitted(Q* q,Cmd* c){
    if(!indexReg)return;
    for(unsigned i=0;i<total;++i){
        auto& s=samples[i];
        if(s.list!=id(c))continue;
        int expected=recorded;
        if(!s.state.compare_exchange_strong(expected,signalling)){s.replayed=true;note("replayed",i,E_PENDING);continue;}
        auto hr=s.capture.submitted(reinterpret_cast<ID3D12CommandQueue*>(q->get_native()));
        s.state=hr==S_OK?inFlight:failed;
        note("signal",i,hr);
    }
}
void closed(Cmd* c){
    if(!indexReg)return;
    for(auto& s:samples){
        Id old=id(c);
        if(s.list.compare_exchange_strong(old,0))s.reset=true;
    }
}
void pump(){
    if(!indexReg||!game)return;
    for(unsigned i=0;i<total;++i){
        auto& s=samples[i];
        if(s.state!=inFlight||s.replayed)continue;
        if(!s.reset){
            static std::atomic_uint pending[total]{};
            if(++pending[i]==90)note("waitingListReset",i,E_PENDING);
            continue;
        }
        int expected=inFlight;
        if(!s.state.compare_exchange_strong(expected,exporting))continue;
        auto hr=s.capture.poll();
        if(hr==E_PENDING){s.state=inFlight;continue;}
        if(hr==S_OK){
            wchar_t base[1024]{};
            int n=std::swprintf(base,1024,L"%ls/%ls-%hs%u",RCVR_RAW_DIRECTORY,game,names[i%planes],i/planes);
            hr=n>0&&n<1024?s.capture.save(base):E_INVALIDARG;
            s.capture.retire();
        }
        s.state=hr==S_OK?done:failed;
        note("save",i,hr);
        return; // bound synchronous QA file work to one surface per present
    }
}
void enable(HMODULE runtime){
    wchar_t file[1024]{};
    auto n=GetModuleFileNameW(nullptr,file,1024);
    if(!n||n>=1024)return;
    auto* name=std::wcsrchr(file,L'\\');
    if(!name)return;
    if(!_wcsicmp(name+1,L"RoboCop-Win64-Shipping.exe"))game=L"rc";
    if(!_wcsicmp(name+1,L"RoboCopUnfinishedBusiness-Win64-Shipping.exe"))game=L"ub";
    if(!game)return;

    auto fn=reinterpret_cast<Reg>(GetProcAddress(runtime,"RCVRRegisterLegacy40"));
    if(fn&&fn(indexed,TRUE))indexReg=fn;
}
void disable(){if(indexReg)indexReg(indexed,FALSE);}
}
