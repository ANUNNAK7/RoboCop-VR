// Diagnostic-only extension used with a matching local ReShade build.
// This code never receives/reconstructs a D3D12 pointer from a descriptor.
namespace shot {
using Hook=void(WINAPI*)(Cmd*,ID3D12GraphicsCommandList*,ID3D12Device*,UINT,const D3D12_RESOURCE_BARRIER*);
using Reg=BOOL(WINAPI*)(Hook,BOOL);
Reg reg{};
enum Phase { empty,recording,recorded,signalling,inFlight,exporting,done,failed };
struct Sample {
    rcvr::readout::Capture capture;
    std::atomic<int> state{empty};
    std::atomic<Id> list{};
    std::atomic<bool> reset{},replayed{};
    unsigned at{},to{};
    Id serial{};
};
// Observe more than one depth pass. UE can first write only skeletal
// geometry. QA compares coverage afterwards, never treats ordinal as proof.
enum Plane : unsigned { velocity, earlyZ, secondZ, thirdZ, sceneColor, secondColor, velocityRaster, planes };
constexpr unsigned total=planes*2;
constexpr const char* names[planes]={"mv","z","zlate","zlast","rgb","rgblate","mvbase"};
Sample samples[total];
unsigned passFrame{},depthPass{},colorPass{};
std::atomic<bool> armed{};
Id dev{},chain{};
Candidate found{};
unsigned startFrame{};
const wchar_t* game{};
static void note(const char* label,unsigned index,HRESULT result=S_OK){
    auto& s=samples[index];
    char msg[256];
    std::snprintf(msg,sizeof(msg),"RCVR_READ %s plane=%s sample=%u frame=%u serial=%llu to=%x hr=%08x",
        label,names[index%planes],index/planes,s.at,s.serial,s.to,unsigned(result));
    log::message(log::level::info,msg);
}
// Called under the metadata gate. One attempt per process, only after stereo
// layout recognition and warmup. No resize, no inference from the menu.
void consider(const DeviceTrace& t,const Candidate& detected){
    if(!reg||!game||startFrame||!detected||t.frame<30||detected.atlasWidth<2600||
        detected.atlasWidth>4608||detected.atlasHeight>2600)return;
    found=detected;dev=t.key;chain=t.chain;startFrame=t.frame;
    armed.store(true);
}
// The scene color target can rotate between consecutive frames. Follow the
// named MRT slot in a live, depth-matched GBuffer bind, then revalidate the
// resource generation against the actual transition and the frame log.
void bound(Registry& db,Id list){
    if(!armed.load())return;
    auto* t=devices.find(dev);
    if(!t||&t->db!=&db||t->chain!=chain||t->frame<startFrame||t->frame>=startFrame+12)return;
    const auto* l=db.lists.slot(list);
    const bool six=found.layout==Layout::sixTargets;
    if(!l||!l->hasDsv||l->rt[8].generation!=found.depth||l->rt[8].inferred)return;
    if(!six&&(l->n==2||l->n==1)){
        const auto& vel=l->rt[l->n-1];
        if(vel.generation&&!vel.inferred&&vel.format==11&&vel.w==found.atlasWidth&&vel.h==found.atlasHeight)
            found.motion=vel.generation;
    }
    if(l->n!=(six?6u:5u))return;
    const auto& col=l->rt[0];
    if(col.generation&&!col.inferred&&col.format==(six?10u:26u)&&col.w==found.atlasWidth&&col.h==found.atlasHeight)
        found.color=col.generation;
    const auto& vel=l->rt[4];
    if(six&&vel.generation&&!vel.inferred&&vel.format==11&&vel.w==found.atlasWidth&&vel.h==found.atlasHeight)
        found.motion=vel.generation;
}
void WINAPI before(Cmd* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade,UINT n,const D3D12_RESOURCE_BARRIER* b){
    if(!armed.load()||!c||!raw||!n||n>256||!b||id(c->get_device())!=dev)return;
    if(!facade)return;
    for(UINT i=0;i<n;++i){
        if(b[i].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION||b[i].Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE)continue;
        const auto& tr=b[i].Transition;
        if(!tr.pResource||(tr.Subresource!=0&&tr.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))continue;
        const bool target=tr.StateBefore==D3D12_RESOURCE_STATE_RENDER_TARGET;
        const bool mv=target&&tr.StateAfter==D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        const bool rgb=target&&(mv||unsigned(tr.StateAfter)==0xc0||unsigned(tr.StateAfter)==0x8||unsigned(tr.StateAfter)==0x80);
        const bool z=tr.StateBefore==D3D12_RESOURCE_STATE_DEPTH_WRITE&&
            (unsigned(tr.StateAfter)==0x60||unsigned(tr.StateAfter)==0xe0);
        if(!rgb&&!z)continue;
        // A barrier array is ordered. StateBefore must describe the
        // pre-batch state of plane 0. Later barriers cannot affect it.
        bool conflict=false;
        for(UINT j=0;j<i;++j){
            if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING){
                const auto& a=b[j].Aliasing;
                if(!a.pResourceBefore||!a.pResourceAfter||
                    a.pResourceBefore==tr.pResource||a.pResourceAfter==tr.pResource)conflict=true;
            }else if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION){
                const auto& prior=b[j].Transition;
                if(prior.pResource==tr.pResource&&
                   (prior.Subresource==0||prior.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))conflict=true;
            }else if(b[j].Type!=D3D12_RESOURCE_BARRIER_TYPE_UAV)conflict=true;
        }
        if(conflict)continue;
        unsigned index;
        DXGI_FORMAT fmt{};
        {
            Lock lock;
            auto* t=devices.find(dev);
            if(!t||t->chain!=chain||t->frame<startFrame||t->frame>=startFrame+12){armed=false;return;}
            auto* surf=t->db.surfaces.slot(id(tr.pResource));
            if(!surf||surf->w!=found.atlasWidth||surf->h!=found.atlasHeight)continue;
            if(passFrame!=t->frame){passFrame=t->frame;depthPass=colorPass=0;}
            if(mv&&surf->generation==found.motion){
                index=velocity;fmt=DXGI_FORMAT_R16G16B16A16_UNORM;
            }else if(target&&tr.StateAfter==D3D12_RESOURCE_STATE_UNORDERED_ACCESS&&
                     surf->generation==found.motion&&found.layout==Layout::separateVelocity){
                index=velocityRaster;fmt=DXGI_FORMAT_R16G16B16A16_UNORM;
            }else if(z&&surf->generation==found.depth){
                if(depthPass>=3)continue;
                index=earlyZ+depthPass++;fmt=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
            }else if(rgb&&surf->generation==found.color){
                if(colorPass>=2)continue;
                index=sceneColor+colorPass++;
                fmt=found.layout==Layout::sixTargets?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R11G11B10_FLOAT;
            }else continue;
            if(samples[index].state!=empty){
                if(samples[index].at==t->frame)continue;
                index+=planes;
            }
            auto& dst=samples[index];
            if(dst.state!=empty)continue;
            dst.at=t->frame;dst.to=unsigned(tr.StateAfter);dst.serial=surf->generation;
            dst.list=id(c);dst.state=recording;
        }
        auto& dst=samples[index];
        auto hr=dst.capture.record(raw,tr.pResource,tr.StateBefore,
            fmt,facade,
            reinterpret_cast<ID3D12Device*>(c->get_device()->get_native()));
        dst.state=hr==S_OK?recorded:failed;
        note("record",index,hr);
    }
}
void submitted(Q* q,Cmd* c){
    if(!reg)return;
    for(unsigned i=0;i<total;++i){
        auto& s=samples[i];
        if(s.list!=id(c))continue;
        int expected=recorded;
        if(!s.state.compare_exchange_strong(expected,signalling)){s.replayed=true;continue;}
        auto hr=s.capture.submitted(reinterpret_cast<ID3D12CommandQueue*>(q->get_native()));
        s.state=hr==S_OK?inFlight:failed;
        note("signal",i,hr);
    }
}
void closed(Cmd* c){
    if(!reg)return;
    for(auto& s:samples){
        Id old=id(c);
        if(s.list.compare_exchange_strong(old,0))s.reset=true;
    }
}
void pump(){
    if(!reg||!game)return;
    for(unsigned i=0;i<total;++i){
        auto& s=samples[i];
        if(s.state!=inFlight||!s.reset||s.replayed)continue;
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
    auto fn=reinterpret_cast<Reg>(GetProcAddress(runtime,"RCVRRegisterLegacy38b"));
    if(fn&&fn(before,TRUE)){reg=fn;log::message(log::level::info,"RCVR_READ legacy observer ready");}
}
void disable(){armed=false;if(reg)reg(before,FALSE);}
}
