#pragma once
#include "marker.hpp"
#include "family_selection.hpp"
#include "../direct/protocol.hpp"
#include <d3d11_4.h>
#include <d3d12.h>
#include <bcrypt.h>

namespace host {
namespace direct_detail {
// An absent override keeps the one-step policy. Empty, malformed and
// unreadable overrides all disable the extra slot selection.
constexpr unsigned parseFamilySelection(DWORD length,wchar_t value,DWORD error) noexcept {
    if(!length)return error==ERROR_ENVVAR_NOT_FOUND?1u:0u;
    return length==1&&value==L'2'?2u:length==1&&value==L'1'?1u:0u;
}
inline unsigned familySelection() noexcept {
    wchar_t value[2]{};
    SetLastError(ERROR_SUCCESS);
    const auto length=GetEnvironmentVariableW(L"RCVR_FAMILY_SELECTION",value,2);
    return parseFamilySelection(length,length==1?value[0]:0,length?ERROR_SUCCESS:GetLastError());
}
// One missed refresh may leave two consecutive real poses ready at once.
// Only keep the first when its age is still close to the usual pipeline.
constexpr bool briefGap(LONG64 period,LONG64 sinceDelivery,LONG64 age) noexcept {
    return period>=6000000&&period<=18000000&&sinceDelivery>22000000&&
           sinceDelivery<=2*period+period/4&&age>=0&&age<=3*period+3000000;
}
// Sample the same publication and fence values receive() already verified.
// The rates include repeats and are NOT the number of unique XR deliveries.
struct FamilyQueue {
    unsigned polls=0,idle=0,pending=0,complete=0,inFlight=0,backlog=0,peakFlight=0,peakBacklog=0;
    unsigned untagged=0,repeat=0,retries=0,recovered=0,gapCandidates=0,gapKept=0;
    LONG64 generation=0,posted=0,finished=0,publications=0,signals=0,ticks=0;
    Clock::time_point last{};
    double seconds=0;
    void sample(LONG64 gen,LONG64 read,LONG64 seq,LONG64 pub,Clock::time_point now) noexcept {
        if(read<0||seq<read||pub<seq||pub-read>direct::ringSize)return;
        if(gen==generation&&posted<=pub&&finished<=seq&&now>last){
            seconds+=std::chrono::duration<double>(now-last).count();
            ++ticks;publications+=pub-posted;signals+=seq-finished;
        }
        generation=gen;posted=pub;finished=seq;last=now;
        ++polls;
        if(pub==read)++idle;
        else if(seq==read)++pending;
        else ++complete;
        const auto queued=unsigned(pub-seq),ready=unsigned(seq-read);
        inFlight+=queued;peakFlight=std::max(queued,peakFlight);
        backlog+=ready;peakBacklog=std::max(ready,peakBacklog);
    }
    void print(bool enabled) const noexcept {
        const double hz=seconds>0?1/seconds:0;
        std::printf("GPU family queue polls=%u idle=%u pending=%u complete=%u in_flight_sum=%u in_flight_max=%u backlog_sum=%u backlog_max=%u host_hz=%.2f posted_hz=%.2f fence_hz=%.2f\n",
            polls,idle,pending,complete,inFlight,peakFlight,backlog,peakBacklog,ticks*hz,publications*hz,signals*hz);
        std::printf("GPU family pickup enabled=%u untagged=%u repeat=%u retry=%u recovered=%u gap_candidates=%u gap_kept=%u\n",
            unsigned(enabled),untagged,repeat,retries,recovered,gapCandidates,gapKept);
    }
};
// A publication means the signal was enqueued, not that the image is
// ready. The same D3D11 context draws both XR views. Do not put an entire
// backlog of pending game frames in front of the next OpenXR submission.
constexpr LONG64 prefetchLimit(LONG64 completed,LONG64 published,bool stereo) noexcept {
    if(completed>=published)return published;
    return completed+(stereo?1:0);
}
static_assert(prefetchLimit(5,9,true)==6&&prefetchLimit(5,9,false)==5);
static_assert(prefetchLimit(6,5,true)==5&&prefetchLimit(0,0,true)==0);
static_assert(prefetchLimit(INT64_MAX,INT64_MAX,true)==INT64_MAX);
constexpr LONG64 firstMarker(LONG64 read,LONG64 queued,LONG64 seq,bool stereo) noexcept {
    const auto next=std::max(read,queued)+1;
    return stereo?next:std::max(next,seq-1);
}
static_assert(firstMarker(4,4,8,true)==5&&firstMarker(4,4,8,false)==7);
static_assert(firstMarker(4,7,8,true)==8&&firstMarker(7,4,8,true)==8);
// For a producer with fresh CPU tags, do not enqueue a wait on a future
// game frame. A missing tag still stages the completed image immediately.
constexpr bool needsPrefetch(bool tags,bool hot) noexcept {return !tags||!hot;}
static_assert(needsPrefetch(false,true)&&needsPrefetch(true,false)&&!needsPrefetch(true,true));
// A single just-completed image may beat its CPU tag by a fraction of
// a frame. Its nonblocking fallback is already being submitted. Avoid
// putting an extra Wait on the NEXT, unfinished image behind it. If the
// same marker is late again, the fallback wins or prefetch resumes.
constexpr bool singleLateTag(bool hot,LONG64 read,LONG64 queued,LONG64 seq) noexcept {
    return hot&&seq>queued&&seq-read==1;
}
static_assert(singleLateTag(true,5,5,6)&&!singleLateTag(true,5,6,6));
static_assert(!singleLateTag(false,5,5,6)&&!singleLateTag(true,5,5,7));
// Optional experiment. Reject malformed, zero and excessive budgets rather
// than adding an unexpected wait to the OpenXR deadline.
constexpr unsigned parseGraceUs(const wchar_t* value) noexcept {
    unsigned us=0;
    for(unsigned i=0;value&&value[i];++i){
        if(i>=3||value[i]<L'0'||value[i]>L'9')return 0;
        us=us*10+unsigned(value[i]-L'0');
    }
    return us<=600?us:0;
}
static_assert(parseGraceUs(nullptr)==0&&parseGraceUs(L"")==0&&parseGraceUs(L"250")==250);
static_assert(parseGraceUs(L"-1")==0&&parseGraceUs(L"601")==0&&parseGraceUs(L"0011")==0);
constexpr bool canRetryTag(LONG64 read,LONG64 seq,LONG64 tried,int adjacent) noexcept {
    return read>0&&seq>read&&seq-read==1&&tried!=seq&&adjacent>=0&&adjacent<=255;
}
static_assert(canRetryTag(7,8,6,0)&&!canRetryTag(7,8,8,1)&&!canRetryTag(7,9,0,1));
static_assert(!canRetryTag(7,7,0,1)&&!canRetryTag(0,1,0,1)&&!canRetryTag(7,8,0,-1));
// A staging copy orders its source in this same immediate context.
// A recycled ring index alone never proves that an image is ordered.
constexpr bool orderedByCopy(LONG64 staged,LONG64 seq) noexcept {
    return seq>0&&staged==seq;
}
static_assert(orderedByCopy(7,7)&&!orderedByCopy(7,7+direct::ringSize)&&!orderedByCopy(0,0));
// A hot tag stream needs a readback only at the frontier. If the last
// receive left a complete pair available, let it take precedence. In
// particular never make it wait behind a later publication. The QA path
// may stage only the very first unread, already published signal.
constexpr LONG64 frontier(LONG64 read,LONG64 queued,LONG64 observed,LONG64 completed,
                          LONG64 published,bool ahead) noexcept {
    if(read<=0||read!=observed||queued>read||published<=read||
       published-read>direct::ringSize||completed<read||completed>read+1)return 0;
    return completed>read||ahead?read+1:0;
}
static_assert(frontier(5,5,5,6,8,false)==6&&frontier(5,5,5,5,8,false)==0);
static_assert(frontier(5,5,5,5,8,true)==6&&frontier(5,5,6,7,8,true)==0);
static_assert(frontier(5,6,5,5,8,true)==0&&frontier(5,5,5,5,5,true)==0);
}
// Only opens named resources produced on the same adapter. A fence is
// acknowledged *after* all D3D11 work reading that slot has been queued.
struct Direct {
    static constexpr int slots=direct::ringSize;
    using Link=rcvr::direct::Link;
    HANDLE mapping=nullptr;
    const unsigned char* rows=nullptr;
    Link* link=nullptr;
    LONG64 token=0,generation=0,waiting=0,read=0;
    Com<ID3D11Device5> device;
    Com<ID3D11DeviceContext4> context;
    Com<ID3D12Device> bridge;
    Com<ID3D11Fence> ready,done;
    Com<ID3D11Texture2D> pair[slots],line[slots];
    UINT width=0,pairHeight=0,greenShift=0;
    D3D11_BOX strip{};
    LONG64 queued=0,staged[slots]{};
    unsigned fast=0;
    LONG64 eyeRequest=0,lastEyeState=0;
    bool disabled=false,showing=false,eyePair=false,connectedOnce=false;
    // The UE stereo family uses the packed format across surface changes.
    // Only its marker scheduling matches the separate-eye transport.
    bool family=false;
    bool requestTags=false;
    bool catchUp=false;
    bool fillGaps=false,fillTwo=false;
    unsigned gapSelected=0,gapSecond=0;
    direct_detail::FamilyQueue familyQueue;
    direct::FamilyTags* tags=nullptr;
    unsigned tagLatest=0,tagOlder=0,tagFallback=0,tagBusy=0,tagOrdered=0;
    unsigned tagLate=0,tagReused=0,tagSingle=0;
    bool tagHot=false,frontierAhead=false;
    LONG64 observed=0,frontierRow=0;
    unsigned tagFrontier=0,tagAhead=0,tagEarly=0,tagRetry=0;
#ifdef RCVR_TEST_SPECTATOR
    // Test only. A late CPU tag generally turns a just-submitted Map into
    // WAS_STILL_DRAWING. Move that one fallback copy after xrEndFrame,
    // giving the producer a second chance to publish without a CPU wait.
    bool deferSingle=false;
    LONG64 deferredRow=0;
    unsigned deferTried=0,deferReady=0,deferStaged=0;
    bool trialDefer(LONG64 seq) noexcept {
        if(!deferSingle||!showing||!tags||!tagHot||read<=0||seq<=read||seq-read!=1||
           queued>=seq||deferredRow==seq)return false;
        deferredRow=seq;
        ++deferTried;
        return true;
    }
    bool stillDeferred() const noexcept {
        return deferSingle&&deferredRow==observed&&observed>read&&observed-read==1&&queued<observed;
    }
#endif
    unsigned graceUs=0,graceChecks=0,graceMatches=0,graceOther=0;
    LONG64 graceTried=0;
    double graceTotal=0,graceMax=0;
    bool raw()const{return (eyeRequest&direct::requestEyes)!=0;}
    Clock::time_point started{},last{};
    // Null generation between desktop and eyes is normal, including late in a mission.
    bool startupExpired(Clock::time_point now)const{
        return !connectedOnce&&!generation&&now-started>std::chrono::seconds(10);
    }
    unsigned received=0,skips=0;
    unsigned markerRows=0,markerWaits=0,markerBounded=0;
    Direct()=default;
    Direct(const Direct&)=delete;
    ~Direct(){close();}
    void reset(){
        if(tags){UnmapViewOfFile(tags);tags=nullptr;}
        if(rows){UnmapViewOfFile(rows);rows=nullptr;}
        generation=waiting=read=observed=frontierRow=graceTried=0;eyePair=tagHot=false;
#ifdef RCVR_TEST_SPECTATOR
        deferredRow=0;
#endif
        for(auto& p:pair)p.reset();
        for(auto& t:line)t.reset();
        queued=0;for(auto& id:staged)id=0;
        ready.reset();done.reset();
    }
    // The marker prefetch can still reference a shared texture after the last
    // projection. Flush alone only submits work. Drain our own context before
    // releasing the session token, with no waits in Present or per frame.
    static bool finishReads(ID3D11Device* d,ID3D11DeviceContext* ctx) noexcept {
        if(!d||!ctx)return false;
        // Use the same command stream that submitted the last shared read.
        // On some real drivers a status-only EVENT query stays S_FALSE even
        // after Flush. A private fence also covers prefetches without an ack.
        Com<ID3D11Device5> d5;
        Com<ID3D11DeviceContext4> c4;
        Com<ID3D11Fence> idle;
        if(SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(d5.put())))&&
           SUCCEEDED(ctx->QueryInterface(IID_PPV_ARGS(c4.put())))&&
           SUCCEEDED(d5->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(idle.put())))&&
           SUCCEEDED(c4->Signal(idle.p,1))){
            c4->Flush();
            const auto deadline=Clock::now()+std::chrono::milliseconds(240);
            do{
                const UINT64 value=idle->GetCompletedValue();
                if(value)return value==1;
                Sleep(1);
            }while(Clock::now()<deadline);
            return idle->GetCompletedValue()==1;
        }
        D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
        Com<ID3D11Query> completed;
        if(FAILED(d->CreateQuery(&desc,completed.put())))return false;
        ctx->End(completed.p);
        ctx->Flush();
        const auto limit=Clock::now()+std::chrono::milliseconds(250);
        do{
            BOOL signaled=FALSE;
            const HRESULT result=ctx->GetData(completed.p,&signaled,sizeof(signaled),0);
            if(result!=S_FALSE)return result==S_OK&&signaled;
            Sleep(1);
        }while(Clock::now()<limit);
        return false;
    }
    bool quiesced=false;
    void quiesce() noexcept {
        if(quiesced||!link||!token||direct::load(link->token)!=token)return;
        quiesced=true;
        if(markerRows)std::printf("GPU marker rows=%u waits=%u bounded=%u\n",
            markerRows,markerWaits,markerBounded);
        if(requestTags)std::printf("GPU family tags latest=%u older=%u fallback=%u busy=%u ordered=%u\n",
            tagLatest,tagOlder,tagFallback,tagBusy,tagOrdered);
        if(requestTags)std::printf("GPU family order late=%u reused=%u single=%u\n",
            tagLate,tagReused,tagSingle);
        if(requestTags)familyQueue.print(catchUp);
        if(requestTags)std::printf("GPU family selection enabled=%u chosen=%u two=%u second=%u\n",
            unsigned(fillGaps),gapSelected,unsigned(fillTwo),gapSecond);
        if(requestTags)std::printf("GPU family frontier enabled=%u ready=%u ahead=%u early=%u retry=%u\n",
            unsigned(frontierAhead),tagFrontier,tagAhead,tagEarly,tagRetry);
#ifdef RCVR_TEST_SPECTATOR
        if(deferSingle)std::printf("GPU family defer attempts=%u cpu_ready=%u staged=%u\n",
            deferTried,deferReady,deferStaged);
#endif
        if(graceUs)std::printf("GPU family grace budget_us=%u attempts=%u matched=%u other=%u total_us=%.1f max_us=%.1f\n",
            graceUs,graceChecks,graceMatches,graceOther,graceTotal,graceMax);
        const bool active=raw()&&generation&&eyePair;
        const auto start=Clock::now();
        if(active)direct::store(link->eyeRequest,eyeRequest|direct::endEyes);
        if(context&&device&&generation){
            const auto begin=Clock::now();
            const bool ok=finishReads(device.p,context.p);
            std::printf("GPU exit reads=%s ms=%.2f\n",ok?"complete":"unconfirmed",
                std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
            std::fflush(stdout);
        }
        if(active){
            while(direct::load(link->token)==token&&direct::load(link->eyeState)!=direct::idleEyes&&
                Clock::now()-start<std::chrono::milliseconds(240))Sleep(1);
            const bool ok=direct::load(link->token)==token&&direct::load(link->eyeState)==direct::idleEyes;
            std::printf("GPU exit producer=%s ms=%.2f\n",ok?"complete":"unconfirmed",
                std::chrono::duration<double,std::milli>(Clock::now()-start).count());
            std::fflush(stdout);
        }
    }
    void close(){
        quiesce();
        if(link){
            if(direct::load(link->token)==token)direct::store(link->token,0);
            UnmapViewOfFile(link);link=nullptr;
        }
        if(mapping){CloseHandle(mapping);mapping=nullptr;}
        reset();
        context.reset();device.reset();bridge.reset();
    }
    void start(DWORD pid,HWND hwnd){
        quiesced=false;
        if(BCryptGenRandom(nullptr,(PUCHAR)&token,sizeof(token),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
            fail("GPU session");
        token=(token&INT64_MAX)|1;
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Link),
                                    direct::channel(pid).c_str());
        if(!mapping||GetLastError()==ERROR_ALREADY_EXISTS)fail("GPU link busy");
        link=static_cast<Link*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Link)));
        if(!link)fail("GPU link");
        connectedOnce=false;started=last=Clock::now();
        link->hwnd=reinterpret_cast<LONG64>(hwnd);
        direct::store(link->pulse,GetTickCount64());
        wchar_t flag[2]{};
        requestTags=family&&!raw()&&GetEnvironmentVariableW(L"RCVR_FAMILY_TAGS",flag,2)==1&&flag[0]==L'1';
        catchUp=requestTags&&GetEnvironmentVariableW(L"RCVR_FAMILY_CATCHUP",flag,2)==1&&flag[0]==L'1';
        const auto selection=requestTags?direct_detail::familySelection():0u;
        fillGaps=selection!=0;fillTwo=selection==2;
        frontierAhead=requestTags&&GetEnvironmentVariableW(L"RCVR_FAMILY_PREFETCH",flag,2)==1&&flag[0]==L'1';
#ifdef RCVR_TEST_SPECTATOR
        wchar_t grace[4]{};
        const auto length=requestTags?GetEnvironmentVariableW(L"RCVR_FAMILY_TAG_GRACE_US",grace,4):0;
        graceUs=length>0&&length<4?direct_detail::parseGraceUs(grace):0;
        deferSingle=requestTags&&!graceUs&&!frontierAhead&&
            GetEnvironmentVariableW(L"RCVR_QA_TAG_DEFER",flag,2)==1&&flag[0]==L'1';
#endif
        if(eyeRequest||requestTags)
            direct::store(link->eyeRequest,eyeRequest|(requestTags?direct::requestFamilyTags:0));
        direct::store(link->token,token);
    }
    void connect(Graphics& g,LONG64 gen){
        reset();
        const auto w=link->width,h=link->height,fmt=link->format;
        const LUID id=link->luid;
        eyePair=direct::load(link->eyeGeneration)==gen;
        if(direct::load(link->generation)!=gen)return;
        if(eyePair&&(!raw()||w!=2*UINT(eyeRequest&65535)||h!=UINT((eyeRequest>>16)&65535)||
                    fmt!=DXGI_FORMAT_R10G10B10A2_UNORM))fail("UE eye size mismatch");
        if(w<320||h<200||w>16384||h>16384||
           (fmt!=DXGI_FORMAT_B8G8R8A8_UNORM&&fmt!=DXGI_FORMAT_R8G8B8A8_UNORM&&
            fmt!=DXGI_FORMAT_R10G10B10A2_UNORM))fail("GPU format");
        if(!bridge){
            Com<IDXGIDevice> dxgi;Com<IDXGIAdapter> adapter;
            hr(g.device->QueryInterface(IID_PPV_ARGS(dxgi.put())),"GPU DXGI");
            hr(dxgi->GetAdapter(adapter.put()),"GPU adapter");
            hr(g.device->QueryInterface(IID_PPV_ARGS(device.put())),"GPU D3D11.4");
            hr(g.context->QueryInterface(IID_PPV_ARGS(context.put())),"GPU context");
            hr(D3D12CreateDevice(adapter.p,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(bridge.put())),"GPU D3D12");
        }
        const auto here=bridge->GetAdapterLuid();
        if(here.LowPart!=id.LowPart||here.HighPart!=id.HighPart)fail("GPU adapter mismatch");
        for(int i=0;i<slots+2;++i){
            HANDLE handle=nullptr;
            auto n=direct::name(token,gen,i);
            hr(bridge->OpenSharedHandleByName(n.c_str(),GENERIC_ALL,&handle),"GPU shared name");
            auto result=i<slots?device->OpenSharedResource1(handle,IID_PPV_ARGS(pair[i].put())):
                device->OpenSharedFence(handle,IID_PPV_ARGS((i==slots?ready:done).put()));
            CloseHandle(handle);
            hr(result,i<slots?"GPU texture open":"GPU fence open");
            if(i<slots){
                D3D11_TEXTURE2D_DESC d{};pair[i]->GetDesc(&d);
                if(d.Width!=w||d.Height!=h||d.SampleDesc.Count!=1||d.Format!=fmt||d.ArraySize!=1||
                   d.MipLevels!=1)fail("GPU shared descriptor");
            }
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT(fmt);
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(direct::load(link->rows)==gen){
            HANDLE data=OpenFileMappingW(FILE_MAP_READ,FALSE,direct::name(token,gen,slots+2).c_str());
            if(data){
                rows=static_cast<const unsigned char*>(MapViewOfFile(data,FILE_MAP_READ,0,0,slots*65536));
                CloseHandle(data);
            }
        }
        if(!rows)for(auto& t:line)hr(device->CreateTexture2D(&d,nullptr,t.put()),"GPU marker");
        if(requestTags&&!eyePair&&!rows){
            // Interlocked reads require write access. The sidecar holds only
            // CPU words. It is optional and unique to this token and surface.
            try{
                HANDLE data=OpenFileMappingW(FILE_MAP_WRITE,FALSE,
                    direct::name(token,gen,direct::familyTagsIndex).c_str());
                if(data){
                    tags=static_cast<direct::FamilyTags*>(MapViewOfFile(data,FILE_MAP_WRITE,0,0,sizeof(*tags)));
                    CloseHandle(data);
                }
            }catch(...){ /* D3D11 staging remains available. */ }
            if(tags&&direct::load(tags->generation)!=gen){UnmapViewOfFile(tags);tags=nullptr;}
            std::printf("GPU family tags connected=%u\n",unsigned(tags!=nullptr));
        }
        // All shared resources have the same validated descriptor
        // until the generation changes. Avoid GetDesc in the XR frame loop.
        width=w;pairHeight=h;
        if(family)std::printf("FAMILY source=%ux%u format=%u\n",w,h,unsigned(fmt));
        greenShift=fmt==DXGI_FORMAT_R10G10B10A2_UNORM?12:8;
        const auto r=marker::strip(w,h);
        strip={r.left,r.y,0,r.right,r.y+1,1};
        generation=gen;connectedOnce=true;
    }
    UINT familyPose(LONG64 seq) const noexcept {
        const auto code=familyCode(seq);
        if(code<0||code>255)return 0;
        const auto pose=direct::load(tags->pose[(seq-1)%slots]);
        return familyCode(seq)==code ? direct::poseCode(pose,seq,code) : 0;
    }
    int familyCode(LONG64 seq) const noexcept {
        if(!tags||seq<=0||direct::load(tags->generation)!=generation)return -1;
        const auto word=direct::load(tags->word[(seq-1)%slots]);
        const int code=direct::familyCode(word,seq);
        if(code<0||(code&marker::rawTag)||(code>255&&!(code&marker::cinemaTag)))return -1;
        return code;
    }
    void selectFamily(LONG64& n,int& tag,LONG64 seq,int latest,int adjacent,int afterGap) noexcept {
        const int next=adjacent>=0?adjacent:afterGap;
        if(next<0||next>255)return;
        if(tag==((next+255)&255)){
            ++familyQueue.repeat;
            // A stale predecessor and one late tag. Re-read that word once.
            // Only advance to the exact completed image bearing the next ID.
            if(latest<0&&n==seq-1){
                ++familyQueue.retries;
                if(catchUp&&familyCode(seq)==next){n=seq;tag=next;++familyQueue.recovered;}
            }
        }else if(tag==((next+1)&255)&&n>read+1&&n>=seq-1&&familyCode(n-1)==next){
            if(adjacent<0){
                ++familyQueue.gapCandidates;
                if(!catchUp)return;
                ++familyQueue.gapKept;
            }
            --n;tag=next;++tagOrdered;
        }
    }
    // Called only after a completed image failed both its nonblocking
    // staging Map and normal CPU-tag recheck. Keep the original fence
    // bound. Never poll a GPU object or look ahead to a newer surface.
    int retryTag(LONG64 seq,int adjacent) noexcept {
        if(!graceUs||!tags||!tagHot||!link||
           !direct_detail::canRetryTag(read,seq,graceTried,adjacent))return -1;
        graceTried=seq;
        ++graceChecks;
        const auto start=Clock::now();
        const auto deadline=start+std::chrono::microseconds(graceUs);
        int tag=-1;
        for(unsigned pass=0;pass<4096;++pass){
            for(unsigned pause=0;pause<32;++pause)YieldProcessor();
            if(Clock::now()>=deadline)break;
            tag=familyCode(seq);
            if(tag>=0)break;
        }
        const auto end=Clock::now();
        const auto elapsed=std::chrono::duration<double,std::micro>(end-start).count();
        graceTotal+=elapsed;
        graceMax=std::max(graceMax,elapsed);
        // An exact producer sequence and the next tracked pose are both
        // required. The normal consume() history checks still apply.
        if(tag<0||end>deadline)return -1;
        if(tag!=adjacent||direct::load(link->token)!=token||
           direct::load(link->generation)!=generation||
           direct::load(tags->generation)!=generation){++graceOther;return -1;}
        ++graceMatches;
        return tag;
    }
    // Pre-stage each pending stereo marker (legacy transport: newest two).
    // At 72 Hz the game
    // can finish two frames in one XR interval. If we only stage the last
    // one, a missed nonblocking Map discards the earlier usable frame too.
    void stageThrough(LONG64 seq,LONG64 completed){
        if(seq<=queued||seq<=read||seq>read+slots)return;
        // The producer signals one increasing fence on one queue. A single
        // GPU wait on the latest completed signal orders every earlier
        // row in this batch. Keep the speculative row AFTER those copies
        // so a late producer cannot block mapping an already ready row.
        LONG64 ordered=0;
        for(auto n=direct_detail::firstMarker(read,queued,seq,eyePair||family);n<=seq;++n){
            const auto idx=(n-1)%slots;
            if(n>ordered){
                ordered=n<=completed?std::min(seq,completed):n;
                hr(context->Wait(ready.p,ordered),"GPU order");
                ++markerWaits;
            }
            context->CopySubresourceRegion(line[idx].p,0,strip.left,0,0,pair[idx].p,0,&strip);
            ++markerRows;
            staged[idx]=queued=n;
        }
        context->Flush();
    }
    void prefetch(){
        const bool hot=!direct_detail::needsPrefetch(tags!=nullptr,tagHot);
        if(hot&&(observed!=read||queued>read)){
#ifdef RCVR_TEST_SPECTATOR
            if(!stillDeferred())return;
#else
            return;
#endif
        }
        if(!showing||disabled||!generation||!link||rows||!ready||waiting||
           direct::load(link->token)!=token||direct::load(link->generation)!=generation)return;
        const auto completed=ready->GetCompletedValue();
        if(completed>INT64_MAX)return;
        // Published only follows successful enqueue of the D3D12 signal.
        // On the direct path the tiny marker copy can already be in flight
        // before the next XR wait returns. stageThrough enqueues a GPU wait.
        const auto published=direct::load(link->published);
#ifdef RCVR_TEST_SPECTATOR
        if(hot&&stillDeferred()){
            // Never queue a wait for a later publication. A successful
            // receive still has to revalidate and fence this exact slot.
            if(published<deferredRow||LONG64(completed)<deferredRow||
               published-read>slots||direct::load(link->generation)!=generation)return;
            if(familyCode(deferredRow)>=0){++deferReady;return;}
            try{
                stageThrough(deferredRow,LONG64(completed));
                ++deferStaged;
            }catch(...){/* receive verifies the device on the next poll */}
            return;
        }
#endif
        if(hot){
            // xrEndFrame is already complete. The fence may have advanced
            // during the XR submission, before the next game Present
            // publishes its matching CPU tag. Avoid a one-period fallback
            // if this is the only available frame. Never wait on the CPU.
            const auto next=direct_detail::frontier(read,queued,observed,LONG64(completed),
                                                    published,frontierAhead);
            if(!next||familyCode(next)>=0||direct::load(link->generation)!=generation)return;
            try{
                stageThrough(next,LONG64(completed));
                frontierRow=next;
                if(next>LONG64(completed))++tagAhead;else ++tagFrontier;
            }catch(...){/* receive verifies the device on the next poll */}
            return;
        }
        const bool stereo=eyePair||family;
        const auto seq=direct_detail::prefetchLimit(LONG64(completed),published,stereo);
        if(direct::load(link->generation)!=generation)return;
        // A ready CPU tag already identifies a displayable slot. Do not
        // put a speculative wait for the following game draw ahead of it.
        const auto finished=std::min(LONG64(completed),published);
        if(tags&&finished>read&&familyCode(finished)>=0)return;
        if(stereo&&seq<published)++markerBounded;
        try{stageThrough(seq,LONG64(completed));}
        catch(...){/* receive handles device removal on the next poll */}
    }
    void chooseFamily(LONG64& n,int& tag,LONG64 seq,LONG64 posted,int latest,int adjacent,
                      int afterGap,const direct_detail::SelectionWindow& window) noexcept {
        const auto original=n;
        selectFamily(n,tag,seq,latest,adjacent,afterGap);
        // Keep the existing contiguous selection and retry intact. The
        // fallback examines only a completed, unread earlier slot, with
        // room for two more publications after the next cumulative ack.
        if(!fillGaps||n!=original||n>seq||posted<seq||n<=read||n-read<2||
           posted-n>2||generation!=window.generation||!window.active())return;
        const auto newest=tag;
        const int earlier=familyCode(n-1);
        if(window.accepts(earlier,newest)){
            --n;tag=earlier;++gapSelected;
        }
        // Never look through a missing metadata word or a non-gameplay
        // image, or retain more than three publications.
        if(fillTwo&&original-read>=3&&posted-original<=1&&earlier>=0&&earlier<=255){
            const int prior=familyCode(original-2);
            if(prior!=earlier&&window.accepts(prior,newest)){
                const auto& mid=window.history->entries[earlier];
                const auto& old=window.history->entries[prior];
                const auto& current=window.history->entries[newest];
                if(mid.seq>old.seq&&mid.seq<=current.seq&&mid.predicted>old.predicted&&
                   mid.predicted<=current.predicted){
                    if(n==original)++gapSelected;
                    n=original-2;tag=prior;++gapSecond;
                }
            }
        }
    }
    ID3D11Texture2D* receive(Graphics& g,int& code,int adjacent=-1,int afterGap=-1,
                            const direct_detail::SelectionWindow& window={}){
        if(direct::load(link->token)!=token)fail("GPU session changed");
        direct::store(link->pulse,GetTickCount64());
        if(eyeRequest){
            const auto v=direct::load(link->eyeState);
            if(v!=lastEyeState&&(!raw()||((v^lastEyeState)&(direct::eyesReady|direct::spectatorReady)))){
                lastEyeState=v;
                std::printf("EYE_PROBE flags=%llx\n",(unsigned long long)v);std::fflush(stdout);
            }
        }
        const LONG64 gen=direct::load(link->generation);
        if(!gen){if(generation)reset();return nullptr;}
        if(gen!=generation){
            try{connect(g,gen);}catch(...){if(gen==direct::load(link->generation))throw;reset();}
            if(!generation)return nullptr;
        }
        const auto completed=ready->GetCompletedValue();
        if(completed>INT64_MAX)fail("GPU lost");
        const auto posted=direct::load(link->published);
        const auto seq=std::min(LONG64(completed),posted);
        if(gen!=direct::load(link->generation))return nullptr;
        if(requestTags)familyQueue.sample(gen,read,seq,posted,Clock::now());
        if(seq<=read||seq-read>slots)return nullptr;
        observed=seq;
        if(rows){
            // Same GPU fence covers the two eye images and the host-visible
            // metadata line. No Map, intermediate flush or polling delay.
            const auto idx=(seq-1)%slots;
            auto* image=pair[idx].p;
            code=marker::read(reinterpret_cast<const uint32_t*>(rows+idx*65536),width,greenShift);
            if(direct::load(link->generation)!=gen){reset();return nullptr;}
            hr(context->Wait(ready.p,seq),"GPU order");
            waiting=seq;last=Clock::now();++fast;
            return image;
        }
        // Never block a new publication on a previous metadata read. Even
        // while the row is pending the other slots can keep moving.
        // When two new poses finish in the same display interval, do not
        // discard the first and then repeat the second on the next refresh.
        // Limit this choice to one predecessor. No waiting on a backlog.
        int latest=familyCode(seq);
        if(latest<0){
            if(tags)++familyQueue.untagged;
            // Metadata often trails the image by one publication. A usable
            // previous tag avoids a copy, Wait and Flush on the XR context.
            bool usable=false;
            if(tags&&tagHot)
                for(auto n=seq-1;n>read;--n)if(familyCode(n)>=0){usable=true;break;}
            if(usable){
                // A concurrent Present can publish the newest tag during
                // the predecessor search. Recheck once, with the original
                // completion bound. The adjacent-pair rule still applies.
                latest=familyCode(seq);
                if(latest>=0)++tagRetry;
            }else if(!tagHot||seq!=frontierRow||seq-read!=1){
                // A frontier row is already queued. If its nonblocking
                // Map misses, leave the hot-path gate in place so the
                // next signal cannot get enqueued ahead of its retry.
                tagHot=direct_detail::singleLateTag(tagHot,read,queued,seq);
                if(tagHot)++tagSingle;
#ifdef RCVR_TEST_SPECTATOR
                if(!trialDefer(seq))
#endif
                    stageThrough(seq,LONG64(completed));
            }
        }
        for(LONG64 n=seq;n>read;--n){
            int tag=n==seq?latest:familyCode(n);
            if(tag<0){
                const auto idx=(n-1)%slots;
                if(staged[idx]!=n)continue;
                D3D11_MAPPED_SUBRESOURCE mapped{};
                auto r=context->Map(line[idx].p,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
                if(r!=DXGI_ERROR_WAS_STILL_DRAWING){
                    hr(r,"GPU metadata");
                    const auto* pixels=static_cast<const uint32_t*>(mapped.pData);
                    code=family?marker::readFamily(pixels,width,pairHeight,greenShift):
                                marker::read(pixels,width,greenShift);
                    context->Unmap(line[idx].p,0);
                    waiting=n;
                    if(requestTags){
                        ++tagFallback;
                        tagHot=n==frontierRow&&code>=0&&code<=255;
                        if(tagHot)++tagEarly;
                    }
                    break;
                }
                // The producer can commit the CPU tag while the host
                // submits its fallback. Default to one exact recheck.
                if(!tags)continue;
                tag=familyCode(n);
#ifdef RCVR_TEST_SPECTATOR
                if(tag<0&&graceUs&&n==seq)tag=retryTag(n,adjacent);
#endif
                if(tag<0)continue;
                ++tagLate;
            }
            chooseFamily(n,tag,seq,posted,latest,adjacent,afterGap,window);
            // receive() bounds n by published and completed. stageThrough()
            // sets staged only after a Wait and copy in this same context.
            // The exact sequence is checked AFTER selecting the predecessor.
            if(!direct_detail::orderedByCopy(staged[(n-1)%slots],n))
                hr(context->Wait(ready.p,n),"GPU order");
            else ++tagReused;
            code=tag;waiting=n;++fast;tagHot=true;
            if(n==seq)++tagLatest;else ++tagOlder;
            break;
        }
        if(!waiting){if(requestTags)++tagBusy;return nullptr;}
        auto* image=pair[(waiting-1)%slots].p;
        if(direct::load(link->generation)!=gen){reset();return nullptr;}
        last=Clock::now();
        return image;
    }
    void release(){
        hr(context->Signal(done.p,waiting),"GPU read fence");context->Flush();
        skips+=unsigned(waiting-read-1);++received;
        read=waiting;waiting=0;
    }
    bool preferred()const{
        return !disabled&&link&&Clock::now()-last<std::chrono::milliseconds(showing?650:150);
    }
};
}
