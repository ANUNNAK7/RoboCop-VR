// Execute the production frame loop against an offline OpenXR stand-in.
// Default: WARP textures, no runtime, headset, Steam request or desktop capture.
// --game-loop: real game and GPU with simulated OpenXR poses/submission sink.
#include "../selftest.hpp"
// Optional QA readback from our own spectator render target. Never linked
// into the shipped executable. Exclude these runs from timing results.
namespace host::tests {
inline double rackTime=-1;
inline void spectator(Graphics& g, IDXGISwapChain1* chain, UINT w, UINT h){
    static const int requested=_wgetenv(L"RCVR_QA_PREVIEW")?_wtoi(_wgetenv(L"RCVR_QA_PREVIEW")):0;
    static int frame=0;
    static int index=0;
    static constexpr double times[]={2.23,5.25,6.18,6.27,8.94,9.12,12.7};
    const bool sample=requested<0&&index<7&&rackTime>=times[index];
    if(!sample&&(requested<=0||++frame!=requested))return;
    Com<ID3D11Texture2D> dst;
    hr(chain->GetBuffer(0,IID_PPV_ARGS(dst.put())),"QA spectator buffer");
    if(sample){
        auto path=std::wstring(L".qa/native10/point")+std::to_wstring(++index)+L".bmp";
        bmp(path.c_str(),read(g,dst.p),w,h);
        std::printf("QA rack frame %d at %.3f\n",index,rackTime);
    }else bmp(L".qa/native10/eye-preview.bmp",read(g,dst.p),w,h);
    std::printf("QA spectator %ux%u\n",w,h);
}
}
#define RCVR_TEST_SPECTATOR
#include "../session.hpp"
#include <cstdlib>

namespace {
using namespace host;
[[noreturn]] void error(int line){std::fprintf(stderr,"FAIL loop at %d\n",line);std::exit(1);}
#define EXPECT(c) do{if(!(c))error(__LINE__);}while(false)

#include "wrist_test.hpp"
struct FakeSwap {
    Com<ID3D11Texture2D> buffers[2];
    int phase=0,images=0,lastRelease=0;
    UINT width=0,height=0;
};
// Test time is independent of the XR clock and the channel's pose sequence.
// A replay of one projection during a resize must never arm scripted input.
struct Settle {
    bool enabled=false,family=false;
    UINT width=0,height=0;
    XrTime first=0,latest=0,started=0;
    unsigned small=0,regressed=0;
    static constexpr int limitSeconds=32;
    bool timedOut=false;
    constexpr bool accept(XrTime time,bool large,bool fresh){
        if(timedOut)return false;
        if(!large){
            if(fresh){++small;if(started)++regressed;}
            first=latest=0;
            return false;
        }
        if(started)return true;
        if(fresh){
            if(!latest||time-latest>100000000)first=time;
            latest=time;
            if(time-first>=600000000)started=time;
        }
        // The frame which starts the stopwatch still used warmup input.
        return false;
    }
};
static_assert([]{
    Settle s;
    if(s.accept(1,false,true)||s.small!=1)return false;
    s.accept(100000000,true,true);
    s.accept(700000000,true,false);
    if(s.started)return false;
    for(XrTime t=800000000;t<=1400000000;t+=100000000)
        if(s.accept(t,true,true))return false;
    Settle expired{};expired.timedOut=true;
    if(expired.accept(1400000000,true,true)||expired.started||expired.first)return false;
    return s.started==1400000000&&s.accept(1410000000,true,true)&&
           !s.accept(1420000000,false,true)&&s.regressed==1;
}());
// A stationary player can receive fresh images with identical transforms.
// Only consume() commits a Family source timestamp. The motion pass can
// release another texture without advancing it, including a restoration.
enum class FamilyDelivery { none,real,forecast,restore,repeat };
struct FamilyCounter {
    XrTime accepted=0;
    bool projected=false;
    FamilyDelivery classify(bool released,bool forecast,XrTime source,XrTime now){
        if(!released)return FamilyDelivery::repeat;
        if(forecast){projected=true;return FamilyDelivery::forecast;}
        const bool restoring=projected&&source==accepted&&source>0;
        projected=false;
        if(source>accepted&&source<=now){accepted=source;return FamilyDelivery::real;}
        return restoring?FamilyDelivery::restore:FamilyDelivery::repeat;
    }
};
struct FamilyWindow {
    struct Event { XrTime at,age; FamilyDelivery kind; bool held=false; };
    struct Summary {
        unsigned slots=0,polls=0,real=0,prediction=0,restored=0,repeated=0,absent=0;
        unsigned gt41=0,gt55=0,gt100=0,held=0;
        XrDuration first=0,tail=0,worst=0,p99=0,age99=0;
        unsigned missed()const{return slots>real?slots-real:0;}
    };
    std::vector<Event> events;
    // Analyze (begin, end] by wall time at xrEndFrame. Include both edges,
    // even if the entire window was a single stall without a projection.
    Summary summarize(XrTime begin,XrTime end,XrDuration period)const{
        EXPECT(begin<end&&period>0);
        Summary s;
        s.slots=unsigned((end-begin+period/2)/period);
        std::vector<XrDuration> gaps,ages;
        auto gap=[&](XrDuration dt){
            if(dt<=0)return;
            gaps.push_back(dt);
            s.gt41+=dt>41000000;s.gt55+=dt>55000000;s.gt100+=dt>100000000;
        };
        auto previous=begin;
        for(const auto& e:events){
            if(e.at<=begin||e.at>end)continue;
            ++s.polls;
            switch(e.kind){
            case FamilyDelivery::real:
                if(!s.real)s.first=e.at-begin;
                gap(e.at-previous);previous=e.at;
                ++s.real;ages.push_back(e.age);break;
            case FamilyDelivery::forecast:++s.prediction;break;
            case FamilyDelivery::restore:++s.restored;break;
            case FamilyDelivery::repeat:++s.repeated;s.held+=unsigned(e.held);break;
            case FamilyDelivery::none:++s.absent;break;
            }
        }
        s.tail=end-previous;
        if(!s.real)s.first=end-begin;
        gap(s.tail);
        auto percentile=[](std::vector<XrDuration>& values){
            std::sort(values.begin(),values.end());
            return values.empty()?XrDuration(0):values[(values.size()*99-1)/100];
        };
        s.p99=percentile(gaps);s.age99=percentile(ages);s.worst=gaps.back();
        return s;
    }
    void print(const char* window,XrTime begin,XrTime end,XrDuration period)const{
        const auto s=summarize(begin,end,period);
        const double seconds=(end-begin)*1e-9;
        std::printf("QA family window=%s start=%.3f seconds=%.3f target_hz=%.2f slots=%u polls=%u actual=%u prediction=%u restored=%u repeat=%u absent=%u missed=%u rate=%.2f dt99=%.2f max=%.2f first_ms=%.2f tail_ms=%.2f gt41=%u gt55=%u gt100=%u age99=%.2f\n",
            window,begin*1e-9,seconds,1.e9/period,s.slots,s.polls,s.real,s.prediction,s.restored,
            s.repeated,s.absent,s.missed(),s.real/seconds,s.p99*1e-6,s.worst*1e-6,
            s.first*1e-6,s.tail*1e-6,s.gt41,s.gt55,s.gt100,s.real?s.age99*1e-6:-1.);
        std::printf("QA family hold window=%s held=%u\n",window,s.held);
    }
};
static void testFamilyCounter(){
    using Kind=FamilyDelivery;
    FamilyCounter c;
    // Constant transform throughout. Releasing another layer, holding a
    // projection or re-releasing its old stamp must never inflate the rate.
    EXPECT(c.classify(true,false,100,101)==Kind::real);
    EXPECT(c.classify(true,false,101,102)==Kind::real);
    EXPECT(c.classify(false,false,101,103)==Kind::repeat);
    EXPECT(c.classify(true,true,101,104)==Kind::forecast);
    EXPECT(c.classify(false,false,101,105)==Kind::repeat);
    EXPECT(c.classify(true,false,101,106)==Kind::restore);
    EXPECT(c.classify(true,false,101,107)==Kind::repeat);
    EXPECT(c.classify(true,false,99,108)==Kind::repeat);
    EXPECT(c.classify(true,false,120,109)==Kind::repeat);
    EXPECT(c.classify(true,true,101,110)==Kind::forecast);
    EXPECT(c.classify(true,false,110,111)==Kind::real);
    constexpr XrDuration ms=1000000,period=13888889;
    FamilyWindow w;
    auto blank=w.summarize(0,1000*ms,period);
    EXPECT(blank.missed()==72&&blank.gt100==1&&blank.p99==1000*ms&&!blank.real);
    w.events={{0,0,Kind::real},{41*ms,1,Kind::real},{96*ms,2,Kind::real},
              {108*ms,0,Kind::forecast},{132*ms,0,Kind::restore},{145*ms,0,Kind::repeat},
              {177*ms,0,Kind::none},{196*ms,3,Kind::real},{400*ms,0,Kind::real}};
    auto s=w.summarize(0,300*ms,period);
    EXPECT(s.slots==22&&s.polls==7&&s.real==3&&s.missed()==19);
    EXPECT(s.prediction==1&&s.restored==1&&s.repeated==1&&s.absent==1);
    EXPECT(s.first==41*ms&&s.tail==104*ms&&s.worst==104*ms&&s.p99==104*ms);
    EXPECT(s.gt41==3&&s.gt55==2&&s.gt100==1&&s.age99==3);
    w.events.clear();
    for(int i=1;i<=100;++i)w.events.push_back({i*period,i*ms,Kind::real});
    s=w.summarize(0,100*period,period);
    EXPECT(!s.missed()&&s.real==100&&s.p99==period&&s.age99==99*ms&&!s.tail);
}
// CPU only. Exercise the real event pump, including an immediate READY
// queued behind STOPPING. No loader, device, swapchain or input bindings.
static void testSessionResume(){
    struct Events {
        std::vector<XrSessionState> states;
        std::size_t next=0;
        int begins=0,ends=0;
        XrResult endResult=XR_SUCCESS;
    };
    enum class Scenario { resume,close,loss };
    for(auto scenario:{Scenario::resume,Scenario::close,Scenario::loss}){
        Events events;
        XR x;
        x.instance=reinterpret_cast<XrInstance>(&events);
        x.session=reinterpret_cast<XrSession>(&events);
        x.xrDestroySession=[](XrSession){return XR_SUCCESS;};
        x.xrPollEvent=[](XrInstance instance,XrEventDataBuffer* buffer){
            auto& e=*reinterpret_cast<Events*>(instance);
            if(e.next==e.states.size())return XR_EVENT_UNAVAILABLE;
            XrEventDataSessionStateChanged change{XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};
            change.session=reinterpret_cast<XrSession>(&e);
            change.state=e.states[e.next++];
            std::memcpy(buffer,&change,sizeof(change));
            return XR_SUCCESS;
        };
        x.xrBeginSession=[](XrSession session,const XrSessionBeginInfo* begin){
            auto& e=*reinterpret_cast<Events*>(session);
            EXPECT(begin->primaryViewConfigurationType==stereo&&e.begins==e.ends);
            ++e.begins;
            return XR_SUCCESS;
        };
        x.xrEndSession=[](XrSession session){
            auto& e=*reinterpret_cast<Events*>(session);
            EXPECT(e.begins==e.ends+1);
            ++e.ends;
            return e.endResult;
        };
        auto poll=[&](std::initializer_list<XrSessionState> states){
            events.states=states;events.next=0;x.events();
        };
        poll({XR_SESSION_STATE_IDLE});
        EXPECT(!x.running&&!x.quit&&!x.parkOnce());
        poll({XR_SESSION_STATE_READY,XR_SESSION_STATE_FOCUSED});
        EXPECT(x.running&&x.focused&&!x.quit&&events.begins==1);
        x.closing=scenario==Scenario::close;
        if(scenario==Scenario::loss)events.endResult=XR_SESSION_LOSS_PENDING;
        poll({XR_SESSION_STATE_STOPPING,XR_SESSION_STATE_IDLE,XR_SESSION_STATE_READY,XR_SESSION_STATE_FOCUSED});
        EXPECT(!x.running&&!x.focused&&events.next==1&&events.ends==1);
        if(scenario!=Scenario::resume){
            EXPECT(x.quit&&!x.parkOnce());
            continue;
        }
        EXPECT(!x.quit&&x.parkOnce()&&!x.parkOnce());
        x.events();
        EXPECT(x.running&&x.focused&&!x.quit&&events.begins==2&&x.pause==XR::PauseStage::none);
        poll({XR_SESSION_STATE_STOPPING,XR_SESSION_STATE_IDLE});
        EXPECT(!x.quit&&!x.running&&!x.focused&&x.parkOnce());
        x.events();x.events();
        EXPECT(!x.quit&&!x.running&&!x.parkOnce()&&events.ends==2);
        poll({XR_SESSION_STATE_EXITING});
        EXPECT(x.quit&&!x.running&&events.begins==2&&events.ends==2);
    }
}
static void testFamilyHold(){
    testSessionResume();
    using Kind=FamilyDelivery;
    constexpr XrDuration period=13888889;
    constexpr XrTime start=3000000000LL;
    const auto space=reinterpret_cast<XrSpace>(std::uintptr_t(1));
    const auto chain=reinterpret_cast<XrSwapchain>(std::uintptr_t(2));
    FamilyDisplayHold hold;
    auto arm=[&]{hold.arm(7,space,chain,250,start-15*period,start);};
    auto valid=[&](XrTime at){return hold.check(at,7,space,chain,true);};
    auto stale=[&](unsigned seq,XrTime stamp,XrTime at){
        PairInfo p{};p.seq=seq;p.predicted=stamp;
        hold.rejected(p,int(seq&255),seq+23,at);
    };
    // Reproduce the UB stall with 23 rejected advancing tags, including
    // 255 -> 0. No new release or new source timestamp until tick 104.
    arm();
    FamilyWindow window;
    FamilyCounter counter;
    const XrTime first=hold.source;
    EXPECT(counter.classify(true,false,first,start)==Kind::real);
    int observed=0;
    for(int tick=1;tick<=103;++tick){
        const auto now=start+tick*period;
        if(observed<=22&&tick==4+(96*observed+11)/22){
            const int age=observed<=15?16+7*observed/15:23-10*(observed-15)/7;
            stale(unsigned(250+15+tick-age),now-age*period,now);
            ++observed;
        }
        const bool progressing=valid(now);
        const bool normal=now-start<=175000000&&now-first<=ViewHistory::maxAge+175000000;
        const bool held=!normal&&progressing;
        const auto kind=counter.classify(false,false,first,now);
        EXPECT(kind==Kind::repeat&&counter.accepted==first&&(normal||held));
        window.events.push_back({now,0,kind,held});
    }
    const auto end=start+104*period;
    window.events.push_back({end,5*period,counter.classify(true,false,end-5*period,end)});
    const auto s=window.summarize(start,end,period);
    EXPECT(observed==23&&s.polls==104&&s.held==93&&s.repeated==103&&s.real==1);
    EXPECT(!s.absent&&!s.prediction&&!s.restored&&s.missed()==103&&s.worst==104*period);
    const auto at=start+4*period,stamp=at-16*period;
    auto begin=[&]{arm();stale(253,stamp,at);EXPECT(valid(at));};
    begin();EXPECT(!hold.check(at,7,space,chain,true,true));
    EXPECT(valid(at+period)); // a real restore does not need another release
    begin();EXPECT(!hold.check(at,7,space,chain,false,true));
    EXPECT(!valid(at+period)); // focus loss during a prediction is terminal
    arm();EXPECT(!valid(start)); // no progress
    begin();stale(253,stamp,at+period);
    EXPECT(valid(at+hold.maxGap)&&!valid(at+hold.maxGap+1));
    begin();EXPECT(!hold.check(at,8,space,chain,true)&&!valid(at));
    begin();EXPECT(!hold.check(at,7,{},chain,true)&&!valid(at));
    begin();EXPECT(!hold.check(at,7,space,{},true)&&!valid(at));
    begin();EXPECT(!hold.check(at,7,space,chain,false)&&!valid(at));
    begin();hold.clear();EXPECT(!valid(at));
    begin();EXPECT(!valid(at-1)&&!valid(at));
    arm();stale(253,at+1,at);EXPECT(!valid(at));
    arm();stale(253,at-hold.maxLag-1,at);EXPECT(!valid(at));
    arm();stale(253,at-ViewHistory::maxAge,at);EXPECT(!valid(at));
    arm();stale(253,stamp,start+hold.maxGap+1);EXPECT(!valid(start+hold.maxGap+1));
    arm();
    for(unsigned i=1;i<=10;++i){
        const auto now=start+i*hold.maxGap;
        stale(250+10*i,now-(i==1?300000000:hold.maxLag),now);
        EXPECT(valid(now));
    }
    EXPECT(valid(start+hold.limit)&&!valid(start+hold.limit+1));
}
static void testFamilySelection(){
    using direct_detail::parseFamilySelection;
    static_assert(parseFamilySelection(0,0,ERROR_ENVVAR_NOT_FOUND)==1);
    static_assert(parseFamilySelection(0,0,ERROR_SUCCESS)==0);
    static_assert(parseFamilySelection(0,0,ERROR_ACCESS_DENIED)==0);
    static_assert(parseFamilySelection(1,L'0',0)==0&&parseFamilySelection(1,L'1',0)==1);
    static_assert(parseFamilySelection(1,L'2',0)==2&&parseFamilySelection(1,L'3',0)==0);
    static_assert(parseFamilySelection(1,L'x',0)==0&&parseFamilySelection(3,L'2',0)==0);
    constexpr XrDuration period=13888889,limit=4*period+1500000;
    constexpr XrTime now=2000000000;
    constexpr int ring=Direct::slots;
    static_assert(ring==5);
    rcvr::direct::FamilyTags tags{};
    Direct d;
    d.tags=&tags;d.fillGaps=true;d.generation=3;
    rcvr::direct::store(tags.generation,3);
    ViewHistory history;
    auto save=[&](unsigned seq,XrTime time){
        auto& p=history.entries[seq&255];p.seq=seq;p.predicted=time;
    };
    // Both tags and slot indices wrap. The newer slot skipped an input
    // sample, so the existing contiguous selection cannot rescue this pair.
    for(unsigned shown:{253u,254u,255u,256u,510u,511u,512u}){
        const int earlier=int((shown+1)&255),newer=int((shown+3)&255);
        const LONG64 seq=3*shown;
        auto put=[&](LONG64 n,int code){
            rcvr::direct::store(tags.word[(n-1)%ring],rcvr::direct::familyTag(n,code));
        };
        history.submitted=now-6*period;
        save(shown,history.submitted);save(shown+1,now-limit);save(shown+3,now-2*period);
        direct_detail::SelectionWindow w{&history,3,now,now-period,period,shown};
        EXPECT(w.accepts(earlier,newer)&&!w.accepts(newer,earlier));
        EXPECT(!w.accepts(earlier,earlier)&&!w.accepts(-1,newer)&&!w.accepts(earlier,256));
        put(seq-1,earlier);put(seq,newer);
        auto verify=[&](int ahead,int back,int expected){
            LONG64 slot=seq;int code=newer;
            const auto prior=d.gapSelected,second=d.gapSecond;
            d.chooseFamily(slot,code,seq,seq+ahead,newer,earlier,-1,w);
            EXPECT(slot==seq-back&&code==expected);
            EXPECT(slot>d.read&&d.gapSelected==prior+unsigned(back>0));
            EXPECT(d.gapSecond==second+unsigned(back==2));
            if(back)EXPECT(seq+ahead-slot<=ring-2);
        };
        auto check=[&](int ahead,bool use){
            verify(ahead,use?1:0,use?earlier:newer);
        };
        for(int ready=1;ready<=ring;++ready)for(int ahead=0;ahead+ready<=ring;++ahead){
            d.read=seq-ready;check(ahead,ready>=2&&ahead<=2);
        }
        d.read=seq-2;
        d.fillGaps=false;check(0,false);d.fillGaps=true;
        w.generation=4;check(0,false);w.generation=3;
        rcvr::direct::store(tags.generation,4);check(0,false);rcvr::direct::store(tags.generation,3);
        put(seq-1+ring,earlier);check(0,false);put(seq-1,earlier);
        w.delivered=now-(2*period+period/4);check(0,true);
        --w.delivered;check(0,false);w.delivered=now-period;
        save(shown+1,now-limit-1);check(0,false);
        save(shown+1,now+1);check(0,false);
        save(shown+257,now-limit);check(0,false); // same low byte, different pose
        save(shown+1,now-limit);save(shown+3,now+1);check(0,false);
        save(shown+3,now-2*period);check(0,true);
        // A duplicate newest pose can hide an unread earlier pair two
        // slots back. Only mode 2 can recover that exact image and tag.
        put(seq-2,earlier);put(seq-1,newer);
        for(unsigned mode:{0u,1u,2u}){
            d.fillGaps=mode!=0;d.fillTwo=mode==2;
            for(int ready=1;ready<=ring;++ready)for(int ahead=0;ahead+ready<=ring;++ahead){
                d.read=seq-ready;
                const bool two=mode==2&&ready>=3&&ahead<=1;
                verify(ahead,two?2:0,two?earlier:newer);
            }
        }
        d.read=seq-3;
        for(int tag:{-1,marker::cinemaTag+7,int(shown&255)}){
            put(seq-1,tag);verify(0,0,newer);
        }
        // Both steps are eligible. Count one selection, preserve a valid
        // first step when the second word is stale or out of budget.
        const int middle=int((shown+2)&255);
        save(shown+2,now-3*period);put(seq-1,middle);
        verify(1,2,earlier);verify(2,1,middle);
        put(seq-2+ring,earlier);verify(0,1,middle);
        put(seq-2,earlier);save(shown+1,now-limit-1);verify(0,1,middle);
        d.fillTwo=false;
        history.reset();check(0,false);
    }
    d.tags=nullptr; // local sidecar, not an OS mapping
}
struct Fake {
    static inline Fake* f=nullptr;
    XR x;
    HANDLE event{};
    bool theater=false,exiting=false,stopped=false,begin=false;
    int frame=0,phase=0,count=0,created=0,destroyed=0,acquired=0,released=0;
    XrTime now=0;
    explicit Fake(bool screen,bool live=false):theater(screen){
        f=this;
        if(live)hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,x.gfx.device.put(),nullptr,x.gfx.context.put()),"D3D11 live test");
        else x.gfx.create(nullptr);
        x.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        for(auto& eye:x.eyes){eye.recommendedImageRectWidth=384;eye.recommendedImageRectHeight=320;}
        x.session=reinterpret_cast<XrSession>(this);
        x.local=reinterpret_cast<XrSpace>(&phase);
        x.view=reinterpret_cast<XrSpace>(&frame);
        x.xrDestroySession=[](XrSession){return XR_SUCCESS;};
        x.xrCreateSwapchain=[](XrSession,const XrSwapchainCreateInfo* c,XrSwapchain* s){
            EXPECT(c->arraySize==1 && c->sampleCount==1 && c->format==f->x.format);
            auto* p=new FakeSwap;
            p->width=c->width;p->height=c->height;
            for(auto& target:p->buffers)target=tests::texture(f->x.gfx,c->width,c->height,f->x.format);
            ++f->created;*s=reinterpret_cast<XrSwapchain>(p);
            return XR_SUCCESS;
        };
        x.xrEnumerateSwapchainImages=[](XrSwapchain s,uint32_t capacity,uint32_t* n,XrSwapchainImageBaseHeader* dest){
            *n=2;
            if(capacity){
                EXPECT(capacity==2);
                for(int i=0;i<2;++i){
                    auto& image=reinterpret_cast<XrSwapchainImageD3D11KHR*>(dest)[i];
                    EXPECT(image.type==XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR);
                    image.texture=reinterpret_cast<FakeSwap*>(s)->buffers[i].p;
                }
            }
            return XR_SUCCESS;
        };
        x.xrDestroySwapchain=[](XrSwapchain s){
            auto* p=reinterpret_cast<FakeSwap*>(s);
            EXPECT(p->phase==0);delete p;++f->destroyed;return XR_SUCCESS;
        };
        x.xrAcquireSwapchainImage=[](XrSwapchain s,const XrSwapchainImageAcquireInfo*,uint32_t* index){
            auto& p=*reinterpret_cast<FakeSwap*>(s);
            EXPECT(p.phase==0);p.phase=1;*index=p.images++%2;
            ++f->acquired;return XR_SUCCESS;
        };
        x.xrWaitSwapchainImage=[](XrSwapchain s,const XrSwapchainImageWaitInfo* wait){
            auto& p=*reinterpret_cast<FakeSwap*>(s);
            EXPECT(p.phase==1&&wait->timeout>0);p.phase=2;return XR_SUCCESS;
        };
        x.xrReleaseSwapchainImage=[](XrSwapchain s,const XrSwapchainImageReleaseInfo*){
            auto& p=*reinterpret_cast<FakeSwap*>(s);
            EXPECT(p.phase==2);p.phase=0;p.lastRelease=++f->released;return XR_SUCCESS;
        };
        x.xrPollEvent=[](XrInstance,XrEventDataBuffer* buffer){
            XrEventDataSessionStateChanged ev{XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};
            ev.session=f->x.session;
            if(!f->begin){ev.state=XR_SESSION_STATE_READY;f->begin=true;}
            else if(!f->x.focused&&!f->exiting)ev.state=XR_SESSION_STATE_FOCUSED;
            else if(f->exiting&&!f->stopped)ev.state=XR_SESSION_STATE_STOPPING;
            else return XR_EVENT_UNAVAILABLE;
            std::memcpy(buffer,&ev,sizeof ev);
            return XR_SUCCESS;
        };
        x.xrBeginSession=[](XrSession,const XrSessionBeginInfo* info){
            EXPECT(info->primaryViewConfigurationType==stereo);return XR_SUCCESS;
        };
        x.xrRequestExitSession=[](XrSession){f->exiting=true;return XR_SUCCESS;};
        x.xrEndSession=[](XrSession){EXPECT(!f->phase);f->stopped=true;return XR_SUCCESS;};
        x.xrWaitFrame=[](XrSession,const XrFrameWaitInfo*,XrFrameState* state){
            EXPECT(++f->frame<50&&f->phase==0);
            f->phase=1;f->now=12345678901234LL+f->frame*11111111LL;
            state->predictedDisplayTime=f->now;
            state->predictedDisplayPeriod=11111111;
            state->shouldRender=f->frame!=1;
            return XR_SUCCESS;
        };
        x.xrBeginFrame=[](XrSession,const XrFrameBeginInfo*){
            EXPECT(f->phase==1);f->phase=2;return XR_SUCCESS;
        };
        x.xrSyncActions=[](XrSession,const XrActionsSyncInfo*){return XR_SESSION_NOT_FOCUSED;};
        x.xrLocateSpace=[](XrSpace space,XrSpace base,XrTime time,XrSpaceLocation* loc){
            EXPECT(space==f->x.view&&base==f->x.local&&time==f->now&&f->phase==2);
            loc->pose=identity();
            loc->locationFlags=f->frame==2?0:XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
            return XR_SUCCESS;
        };
        x.xrLocateViews=[](XrSession,const XrViewLocateInfo* info,XrViewState* state,uint32_t cap,
                            uint32_t* n,XrView* views){
            EXPECT(info->space==f->x.local&&info->displayTime==f->now&&cap==2&&!f->theater);
            state->viewStateFlags=f->frame==3?0:XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
            *n=2;
            for(int i=0;i<2;++i){
                views[i].pose=identity();
                views[i].pose.position.x=i?.032f:-.032f;
                views[i].fov={-.72f,.81f,.71f,-.78f};
            }
            return XR_SUCCESS;
        };
        x.xrEndFrame=[](XrSession,const XrFrameEndInfo* info){
            EXPECT(f->phase==2&&info->displayTime==f->now&&info->environmentBlendMode==opaque);
            EXPECT(f->acquired==f->released);
            f->phase=0;
            if(f->exiting||f->frame<3||(!f->theater&&f->frame==3)){
                EXPECT(info->layerCount==0&&!info->layers);return XR_SUCCESS;
            }
            EXPECT(info->layerCount==1&&info->layers&&info->layers[0]->space==f->x.local);
            auto layer=info->layers[0];
            if(f->theater){
                EXPECT(layer->type==XR_TYPE_COMPOSITION_LAYER_QUAD);
                auto& q=*reinterpret_cast<const XrCompositionLayerQuad*>(layer);
                EXPECT(q.eyeVisibility==XR_EYE_VISIBILITY_BOTH&&q.subImage.swapchain&&q.pose.position.z<0);
            }else{
                EXPECT(layer->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
                auto& p=*reinterpret_cast<const XrCompositionLayerProjection*>(layer);
                EXPECT(p.viewCount==2&&p.views[0].subImage.swapchain!=p.views[1].subImage.swapchain);
                EXPECT(p.views[0].pose.position.x<0&&p.views[1].pose.position.x>0);
            }
            if(++f->count==(f->theater?1:27))SetEvent(f->event);
            return XR_SUCCESS;
        };
    }
    Clock::time_point start{};
    Settle settle{};
    bool familyQA=false,stillHead=false;
    FamilyCounter familyCounter;
    FamilyWindow familyWindow;
    void familyEvent(XrTime submitted,FamilyDelivery kind){
        if(!familyQA||still||impact||(settle.enabled&&(!settle.started||now<=settle.started)))return;
        const XrTime startTime=settle.enabled?settle.started:
            std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count();
        EXPECT(!StereoFeed::measuredHold||kind==FamilyDelivery::repeat);
        familyWindow.events.push_back({submitted-startTime,
            kind==FamilyDelivery::real?submitted-familyCounter.accepted:0,kind,StereoFeed::measuredHold});
    }
    int projections=0,distinct=0,lastImage=0;
    std::vector<double> arrivals,sourceTimes,actualPairs,withPrediction;
    XrPosef previousPose{};
    XrCompositionLayerProjectionView releasedViews[2]{};
    bool predictedSubmission=false;
    unsigned samePose=0,realCount=0,predictionCount=0,restoredCount=0;
    std::vector<int> ages;
    std::vector<int> contactAges;
    unsigned contactProjections=0,contactMissed=0;
    bool inContact() const {
        return fight&&elapsed>=(entry?4.3:29.3)&&elapsed<=(entry?11.4:36.4);
    }
    std::vector<std::pair<float,XrTime>> trace;
    float minX=1,maxX=-1,minYaw=1,maxYaw=-1;
    bool still=false,impact=false,displaySoak=false,officer=false,crossDraw=false;
    bool loadSweep=false;
    unsigned loadRound=0;
    static constexpr int burstLimit=42;
    int stillCount=12;
    int captured=0;
    UINT stillWidth=0,stillHeight=0;
    Com<ID3D11Texture2D> stillFrames[burstLimit];
    void captureStill(ID3D11Texture2D* tex,XrRect2Di r){
        if(captured==stillCount||elapsed<(impact?4.6:3.0)||distinct<50)return;
        if(impact){
            constexpr int patch=896;
            if(r.extent.width<patch||r.extent.height<patch)fail("impact crop");
            r.offset.x+=(r.extent.width-patch)/2;
            r.offset.y+=(r.extent.height-patch)/2;
            r.extent={patch,patch};
            std::printf("QA burst %d %.5f\n",captured,elapsed);
        }
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        const auto w=UINT(r.extent.width),h=UINT(r.extent.height);
        const auto ox=UINT(r.offset.x),oy=UINT(r.offset.y);
        EXPECT(ox<d.Width&&oy<d.Height&&w<=d.Width-ox&&h<=d.Height-oy);
        if(uint64_t(w)*h>7200000)fail("still readback over 7.2 MP");
        if(!captured){stillWidth=w;stillHeight=h;}
        if(stillWidth!=w||stillHeight!=h)fail("still size changed");
        d.Width=w;d.Height=h;d.MiscFlags=0;d.BindFlags=0;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        auto& dst=stillFrames[captured];
        hr(x.gfx.device->CreateTexture2D(&d,nullptr,dst.put()),"still staging");
        D3D11_BOX box{ox,oy,0,ox+w,oy+h,1};
        x.gfx.context->CopySubresourceRegion(dst.p,0,0,0,0,tex,0,&box);
        ++captured;
    }
    void writeStills(){
        // Defer CPU reads and writes until the entire burst has been submitted.
        // Blocking on each image could reset the temporal filter under test.
        tests::Pixels pixels(stillWidth*stillHeight);
        for(int i=0;i<captured;++i){
            auto& dst=stillFrames[i];
            D3D11_MAPPED_SUBRESOURCE map{};
            hr(x.gfx.context->Map(dst.p,0,D3D11_MAP_READ,0,&map),"still map");
            for(UINT row=0;row<stillHeight;++row)
                std::memcpy(&pixels[row*stillWidth],static_cast<const char*>(map.pData)+row*map.RowPitch,4*stillWidth);
            x.gfx.context->Unmap(dst.p,0);
            dst.reset();
            wchar_t path[96]{};
            std::swprintf(path,96,L".qa/native16/still%02d.bmp",i);
            tests::bmp(path,pixels,stillWidth,stillHeight);
        }
        std::printf("QA static captures=%d/%d right=%ux%u\n",captured,stillCount,stillWidth,stillHeight);
        std::fflush(stdout);
    }
    static XrPosef head(){
        auto p=identity();
        if(f->stillHead||f->still||f->impact||_wgetenv(L"RCVR_QA_TWIN")||_wgetenv(L"RCVR_QA_BRAWL"))return p;
        if(f->loadSweep){
            // Repeat exactly the same head path every nine seconds.
            // Independent x/y phases keep even slow turns distinguishable.
            const double a=f->elapsed*6.283185307179586/9.;
            p.position.x=.045f*std::sin(a);
            p.position.y=.018f*std::cos(a);
            const float half=.187f*float(std::sin(2*a));
            p.orientation.y=std::sin(half);
            p.orientation.w=std::cos(half);
            return p;
        }
        p.position.x=.045f*std::sin(f->frame*.021f);
        p.position.y=.018f*std::cos(f->frame*.026f);
        // Keep the simulated head straight during a measured walk, then
        // exercise the same yaw range as the other live render checks.
        const auto halfYaw=f->fight?(f->elapsed>(f->entry?4.5:29.5)?.187f*std::sin(float(2*(f->elapsed-(f->entry?4.5:29.5)))):0.f):(f->loot||f->salvo) ? (f->elapsed>17?.40f*std::sin(float(2*(f->elapsed-17))):0.f) : f->route ? (f->elapsed>17.15?.187f*std::sin(float(2*f->elapsed)):0.f) : f->sweep ? float(.68*std::sin(f->elapsed*.875)) : f->walk ? (f->elapsed>f->millis*.001+1.6 ?
            .187f*std::sin(float((f->elapsed-f->millis*.001-1.6)*2.5)) : 0.f) :
            .187f*std::sin(f->frame*.013f);
        p.orientation.y=std::sin(halfYaw);
        p.orientation.w=std::cos(halfYaw);
        if(f->fixture==feet){
            p.position.y-=.31f;
            const float a=-.715f*float(std::clamp(std::min(f->elapsed-1.6,10.-f->elapsed),0.,1.));
            const auto y=p.orientation.y,w=p.orientation.w;
            p.orientation={w*std::sin(a),y*std::cos(a),-y*std::sin(a),w*std::cos(a)};
        }
        if(f->manual||f->surface){
            // During insertion the magwell would otherwise fall outside
            // the 16:9 spectator crop even though both eyes can see it.
            const float a=-.21f*float(std::clamp(std::min(f->elapsed-4.9,10.-f->elapsed),0.,1.));
            const auto y=p.orientation.y,w=p.orientation.w;
            p.orientation={w*std::sin(a),y*std::cos(a),-y*std::sin(a),w*std::cos(a)};
        }
        if(f->officer){
            const auto time=f->elapsed;
            const float gaze=float(std::clamp(std::min((time-13.25)/.8,(18.25-time)/.8),0.,1.));
            const float yaw=gaze*(-.56f)+(1-gaze)*halfYaw;
            const float pitch=-.17f-.651f*gaze;
            p.orientation={std::cos(yaw)*std::sin(pitch),std::sin(yaw)*std::cos(pitch),
                           -std::sin(yaw)*std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
        }
        if(f->loot&&f->elapsed>12){
            const float pitch=-.34f*float(std::min(1.,f->elapsed-12));
            const auto y=p.orientation.y,w=p.orientation.w;
            p.orientation={w*std::sin(pitch),y*std::cos(pitch),-y*std::sin(pitch),w*std::cos(pitch)};
        }
        if(f->rack){
            const auto t=f->elapsed;
            const float s=f->gun==16?float(std::clamp(std::max(std::min((t-1.10)/.52,(3.43-t)/.55),std::min((t-11.45)/.7,(14.35-t)/.55)),0.,1.)):0.f;
            const float a=-.17f-.49f*s;
            const float yaw=s*.225f+float(std::clamp((t-13.8)*.6,0.,1.))*.39f*std::sin(float((t-13.8)*3.1));
            const float y=std::sin(yaw),w=std::cos(yaw);
            p.orientation={w*std::sin(a),y*std::cos(a),-y*std::sin(a),w*std::cos(a)};
        }
        if(f->kit){
            const double t=f->elapsed-(f->gun==16?3.5:0.);
            const float blend=float(std::clamp(std::min((t-1.10)/.68,(3.36-t)/.72),0.,1.));
            const float pitch=-.625f*blend;
            const auto y=p.orientation.y,w=p.orientation.w;
            p.orientation={w*std::sin(pitch),y*std::cos(pitch),-y*std::sin(pitch),w*std::cos(pitch)};
        }
        return p;
    }
    static XrPosef eyePose(int i){
        auto p=head();
        const float side=i?.032f:-.032f;
        const auto q=p.orientation;
        p.position.x+=side*(1-2*(q.y*q.y+q.z*q.z));
        p.position.y+=side*2*(q.x*q.y+q.z*q.w);
        p.position.z+=side*2*(q.x*q.z-q.w*q.y);
        return p;
    }
    void testSticks(){
        // Standalone action polling. The --game-loop path below deliberately
        // has no active stick actions and must never move a live character.
        x.focused=true;
        x.hands[0]=1;x.hands[1]=2;
        x.controllers[0]=reinterpret_cast<XrSpace>(&x.controllers[0]);
        x.controllers[1]=reinterpret_cast<XrSpace>(&x.controllers[1]);
        x.thumbstick=reinterpret_cast<XrAction>(&x.thumbstick);
        x.xrSyncActions=[](XrSession,const XrActionsSyncInfo*){return XR_SUCCESS;};
        x.xrGetActionStatePose=[](XrSession,const XrActionStateGetInfo*,XrActionStatePose* s){
            s->isActive=XR_TRUE;return XR_SUCCESS;
        };
        x.primary=reinterpret_cast<XrAction>(&x.primary);
        x.secondary=reinterpret_cast<XrAction>(&x.secondary);
        x.xrGetActionStateFloat=[](XrSession,const XrActionStateGetInfo*,XrActionStateFloat* s){
            s->isActive=XR_TRUE;return XR_SUCCESS;
        };
        x.xrGetActionStateBoolean=[](XrSession,const XrActionStateGetInfo* i,XrActionStateBoolean* s){
            s->isActive=XR_TRUE;
            s->currentState=i->subactionPath==1?i->action==f->x.primary:i->action==f->x.secondary;
            return XR_SUCCESS;
        };
        x.xrLocateSpace=[](XrSpace space,XrSpace,XrTime time,XrSpaceLocation* loc){
            loc->pose=identity();
            loc->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
            if(!(time==6&&space==f->x.controllers[0])&&!(time==2&&space==f->x.controllers[1])&&!(time==3&&space==f->x.view))
                loc->locationFlags|=XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            return XR_SUCCESS;
        };
        x.xrGetActionStateVector2f=[](XrSession,const XrActionStateGetInfo* i,XrActionStateVector2f* s){
            EXPECT(i->action==f->x.thumbstick&&i->type==XR_TYPE_ACTION_STATE_GET_INFO);
            EXPECT(i->subactionPath==1||i->subactionPath==2);
            EXPECT(s->type==XR_TYPE_ACTION_STATE_VECTOR2F);
            s->isActive=!(f->frame==4&&i->subactionPath==2);
            s->currentState=i->subactionPath==1?XrVector2f{-.5f,1.f}:XrVector2f{-1.f,.25f};
            return XR_SUCCESS;
        };
        auto a=x.input(1,false,{},true);
        EXPECT(a.armsActive&&a.face==6&&!a.recenter&&!x.input(2,false,{},true).armsActive);
        EXPECT(a.sticksActive&&!x.input(1,false,{}).sticksActive&&!x.input(1,true,{},true).sticksActive);
        EXPECT(x.input(2,false,{},true).sticksActive&&!x.input(3,false,{},true).sticksActive);
        const auto single=x.input(6,false,{},true);
        EXPECT(single.sticksActive&&!single.armsActive&&single.rightOnly&&!single.raw[0].valid&&single.raw[1].valid);
        StereoFeed::AxisRun run;
        wire::Packet one;one.flags=wire::live;one.valid=23;
        wire::writeHands(one,63,true,true);
        EXPECT(!(one.valid&wire::armsValid));
        run.write(one,single,10000000,true);
        wire::writeHands(one,63,true,true);
        EXPECT((one.valid&wire::armsValid)&&(one.valid>>24)==1&&((one.valid>>10)&63)==35);
        for(int i=1;i<=360;++i)run.write(one,single,10000000ll*(1+i),true);
        EXPECT((one.valid>>24)==255);
        run.write(one,single,4000000000ll,true);
        EXPECT((one.valid>>24)==1);
        run.write(one,single,4010000000ll,false);EXPECT(run.run==0);
        frame=4;
        EXPECT(x.input(4,false,{},true).sticksActive&&x.input(4,false,{},true).sticks[1].x==0);
        x.focused=false;
        EXPECT(!x.input(5,false,{},true).sticksActive);
        wire::Packet p;
        p.flags=wire::live;p.valid=31;
        wire::writeSticks(p,a.sticks[0].x,a.sticks[0].y,a.sticks[1].x,a.sticks[1].y);
        EXPECT((p.valid&wire::sticksValid)&&p.sticks[0]==-64&&p.sticks[1]==127&&p.sticks[2]==-127&&p.sticks[3]==32);
        wire::writeSticks(p,0,1.1f,0,0);
        EXPECT(!(p.valid&wire::sticksValid));
        wire::writeHands(p,a.face,true);
        EXPECT((p.valid&0x3f00)==0x1900);
        wire::writeHands(p,48,true);
        EXPECT((p.valid&0xfc00)==0xc000);
        wire::writeHands(p,a.face,false);
        EXPECT(!(p.valid&0xc000));
        EXPECT((p.valid&0x3f00)==wire::previewHands);
        p.flags|=wire::desktop;
        wire::writeHands(p,15,true);
        EXPECT((p.valid&0x3f00)==0);
        wire::writeSticks(p,1,1,1,1);
        EXPECT(!(p.valid&wire::sticksValid));
    }
    enum Fixture {ordinary,menu,pause,heal,sprint,feet,wheel,spike} fixture=ordinary;
    int pauseQuads=0,resumeFrames=0;
    bool resume=false,wall=false;
    int testSeconds=13,gun=0;
    bool volley=false,factory=false,landing=false;
    bool route=false,range=false,peek=false,loot=false,salvo=false;
    bool entry=false,fight=false,gapTest=false,hudScan=false,soak=false,rack=false,surface=false,exercise=false,manual=false,kit=false,action=false,scan=false,walk=false,sweep=false;
    int forward=0,rightward=0,turn=0,millis=0;
    static XrVector3f kitHand(int slot,double t){
        const XrVector3f rest{.14f,-.21f,-.36f},hip{.30f,-.75f,.035f},back{.21f,-.105f,.13f};
        const int n=t>=4.65;
        const double phase=t-(n?3.5:0.);
        const auto target=(slot==17)!=bool(n)?hip:back;
        float k=float(std::clamp(std::min((phase-1.10)/.60,(3.48-phase)/.65),0.,1.));
        k=k*k*(3.f-2.f*k);
        return {rest.x+(target.x-rest.x)*k,rest.y+(target.y-rest.y)*k,rest.z+(target.z-rest.z)*k};
    }
    double elapsed=0;
    // Recorded in XR metres (right, up, -forward). The fixed shooting
    // palm is 31.5 cm ahead. Move the other hand below the receiver
    // before approaching the feed so it cannot enter through a side wall.
    static XrVector3f manualHand(int slot,bool right,double t){
        if(right)return {.08f,-.185f,-.315f};
        const auto blend=[t](XrVector3f a,XrVector3f b,double start,double end){
            float k=float(std::clamp((t-start)/(end-start),0.,1.));
            k=k*k*(3.f-2.f*k);
            return XrVector3f{a.x+(b.x-a.x)*k,a.y+(b.y-a.y)*k,a.z+(b.z-a.z)*k};
        };
        const XrVector3f rest{-.25f,-.28f,-.225f},shoulder{-.21f,-.105f,.13f};
        const XrVector3f low{-.23f,-.42f,-.15f};
        // Auto-9 measured fit + payload centre - left palm pocket, then
        // travel along the 15 degree magazine axis. AKM takes a curved
        // magazine in front of the trigger, with a higher grip on the rail.
        const auto mag=[slot](float distance){
            if(slot==16)return XrVector3f{.0017f,-.195f+.965926f*distance,-.3044f-.258819f*distance};
            return XrVector3f{.014f,-.27f+.7f*distance,-.425f};
        };
        const XrVector3f below=mag(-.22f),in=mag(.012f);
        const XrVector3f clear{-.112f,-.22f,-.345f};
        const XrVector3f slide=slot==16?XrVector3f{.025f,-.09f,-.442f}:XrVector3f{.03f,-.095f,-.496f};
        const XrVector3f back{slide.x,slide.y,slide.z+.12f};
        if(t<5.5)return blend(rest,shoulder,4.45,5.25);
        if(t<6.35)return blend(shoulder,low,5.85,6.35);
        if(t<7.15)return blend(low,below,6.35,6.98);
        if(t<8.5)return blend(below,in,7.15,8.10);
        if(t<9.10)return blend(in,clear,8.58,9.10);
        if(t<10.15)return blend(clear,slide,9.10,9.72);
        if(t<11.15)return blend(slide,back,10.15,10.75);
        return blend(back,rest,11.15,11.95);
    }
    HANDLE pace=nullptr;
    XrDuration interval=13888889;
    Clock::time_point deadline{};
    int liveTest(const std::wstring& file,const std::wstring& mode){
        // Only test binaries accept these opt-in live gesture fixtures.
        // No save calls or direct manipulation of actor transforms.
        const bool automatic=mode==L"--xr17"||mode==L"--xr16";
        const auto warm=_wgetenv(L"RCVR_QA_SETTLE");
        settle.enabled=(automatic||mode==L"--pace72")&&warm&&std::wcscmp(warm,L"1")==0;
        const auto familyMode=_wgetenv(L"RCVR_UE_FAMILY");
        familyQA=_wgetenv(L"RCVR_QA_FAMILY")||(familyMode&&!std::wcscmp(familyMode,L"1"));
        settle.family=settle.enabled&&familyQA;
        const auto stationary=_wgetenv(L"RCVR_QA_STILL_HEAD");
        stillHead=familyQA&&stationary&&!std::wcscmp(stationary,L"1");
        StereoFeed::measuredPoseTime=0;StereoFeed::measuredHold=false;
        const auto flag=_wgetenv(L"RCVR_QA_STATIC");
        factory=mode==L"--xr16"&&_wgetenv(L"RCVR_QA_FACTORY")!=nullptr;
        entry=factory||(mode==L"--xr16"&&_wgetenv(L"RCVR_QA_ENTRY")!=nullptr);
        landing=!entry&&mode==L"--xr16"&&_wgetenv(L"RCVR_QA_LANDING")!=nullptr;
        fight=entry||landing||(mode==L"--xr16"&&_wgetenv(L"RCVR_QA_FIGHT")!=nullptr);
        hudScan=automatic&&_wgetenv(L"RCVR_QA_SCAN")!=nullptr;
        still=automatic&&flag&&!std::wcscmp(flag,L"1");
        impact=automatic&&!still&&mode==L"--xr17"&&_wgetenv(L"RCVR_QA_IMPACT")!=nullptr;
        if(impact)stillCount=burstLimit;
        const bool pathTest=_wgetenv(L"RCVR_QA_PATH")!=nullptr;
        if(automatic||pathTest||settle.family)for(auto& eye:x.eyes){
            // Deliberately non-square simulated runtime recommendation.
            const bool large=_wgetenv(L"RCVR_QA_LARGE")!=nullptr;
            const bool vd200=_wgetenv(L"RCVR_QA_VD200")!=nullptr;
            eye.recommendedImageRectWidth=vd200?4224:large?2992:2112;
            eye.recommendedImageRectHeight=vd200?4608:large?3264:2304;
            eye.maxImageRectWidth=eye.maxImageRectHeight=vd200?8192:4096;
        }
        soak=automatic||mode==L"--soak16"||mode==L"--soak17"||mode==L"--supersoak17";
        kit=mode==L"--kit16"||mode==L"--kit17";
        action=mode==L"--use";
        route=mode==L"--stairs16";
        loot=mode==L"--loot16";
        salvo=mode==L"--salvo16";
        range=salvo||loot||mode==L"--range16";
        peek=mode==L"--peek16";
        sweep=mode==L"--scan-pan";
        scan=sweep||route||range||peek||mode==L"--scan";
        walk=mode.rfind(L"--walk:",0)==0;
        wall=walk&&_wgetenv(L"RCVR_QA_WALL")!=nullptr;
        if(walk){
            if(std::swscanf(mode.c_str(),L"--walk:%d:%d:%d:%d",&forward,&rightward,&turn,&millis)!=4
               ||forward<-100||forward>100||rightward<-100||rightward>100||turn<-100||turn>100
               ||millis<50||millis>6000)return 2;
        }
        manual=mode==L"--manual16"||mode==L"--manual17";
        gapTest=manual&&_wgetenv(L"RCVR_QA_RELOAD_GAP")!=nullptr;
        rack=mode==L"--rack16"||mode==L"--rack17";
        surface=soak||rack||mode==L"--grip16"||mode==L"--grip17";
        exercise=surface||manual||kit||action||scan||walk||mode==L"--exercise16"||mode==L"--exercise17";
        resume=mode==L"--resume";
        fixture=mode==L"--menu"?menu:(mode==L"--pause"||resume)?pause:mode==L"--heal"?heal:
                mode==L"--sprint"?sprint:mode==L"--feet"?feet:mode==L"--wheel"?wheel:mode==L"--spike"?spike:ordinary;
        x.menuControls=fixture!=ordinary||soak;
        if(x.menuControls&&!soak){exercise=scan=true;}
        x.previewHands=!exercise;
        if(exercise||mode==L"--hold16"||mode==L"--hold17"){
            gun=mode.back()==L'6'?16:17;
            testSeconds=16;
        }
        if(kit)testSeconds=14;
        if(action||scan||walk){gun=16;testSeconds=walk?5+(millis+999)/1000:scan?10:7;}
        if(x.menuControls)testSeconds=fixture==menu?13:fixture==feet?12:fixture==heal?7:10;
        if(resume)testSeconds=19;
        if(walk&&_wgetenv(L"RCVR_QA_BRAWL"))testSeconds+=4;
        if(route)testSeconds=21;
        if(fight)testSeconds=entry?15:41;
        if(range)testSeconds=(loot||salvo)?22:15;
        if(mode==L"--cinema")testSeconds=52;
        // Exercise multiple UE collection intervals on a loaded level. Only
        // move the simulated head, without gamepad commands or readbacks.
        displaySoak=automatic&&!still&&!impact&&!fight&&_wgetenv(L"RCVR_QA_DISPLAY_SOAK");
        loadSweep=displaySoak&&settle.family&&_wgetenv(L"RCVR_QA_REPEAT_VIEW");
        if(displaySoak)testSeconds=loadSweep?108:155;
        officer=(mode==L"--manual16"||mode==L"--grip16")&&_wgetenv(L"RCVR_QA_OFFICER");
        if(officer)testSeconds=20;
        if(settle.enabled)testSeconds=std::max(testSeconds,18);
        volley=automatic&&settle.enabled&&!still&&!fight&&!displaySoak&&
               mode==L"--xr16"&&_wgetenv(L"RCVR_QA_VOLLEY");
        if(volley)testSeconds=30;
        crossDraw=officer&&surface&&_wgetenv(L"RCVR_QA_CROSS_DRAW");
        if(manual)x.menuControls=true; // production routing, including pulse gating
        const bool coarseClock=manual&&_wgetenv(L"RCVR_QA_COARSE_CLOCK");
        if(pathTest||soak||(manual&&!coarseClock)||fixture==spike||mode==L"--pace90"||mode==L"--pace72"||mode==L"--high"||mode==L"--ultra"||mode==L"--super"||mode==L"--fast"){
            if(!pathTest&&!manual&&fixture!=spike&&mode!=L"--pace72" && !(automatic && _wgetenv(L"RCVR_QA_72HZ")))interval=soak?8333333:11111111;
            pace=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
            if(!pace)fail("High resolution timer");
        }
        GameWindow game;game.file=file;game.find();
        if(!game.hwnd)fail("No matching game window");
        const std::wstring name=L"Local\\RCVR-test-"+std::to_wstring(GetCurrentProcessId());
        event=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
        EXPECT(event);
        Stop stop(name);
        for(int i=0;i<2;++i){
            x.controllers[i]=reinterpret_cast<XrSpace>(&x.controllers[i]);
            x.pointers[i]=reinterpret_cast<XrSpace>(&x.pointers[i]);x.hands[i]=i+1;
        }
        x.xrSyncActions=[](XrSession,const XrActionsSyncInfo*){return XR_SUCCESS;};
        x.trigger=reinterpret_cast<XrAction>(&x.trigger);
        x.thumbstick=reinterpret_cast<XrAction>(&x.thumbstick);
        x.secondary=reinterpret_cast<XrAction>(&x.secondary);
        x.primary=reinterpret_cast<XrAction>(&x.primary);
        x.stickClick=reinterpret_cast<XrAction>(&x.stickClick);
        x.menuClick=reinterpret_cast<XrAction>(&x.menuClick);
        x.xrGetActionStateBoolean=[](XrSession,const XrActionStateGetInfo* i,XrActionStateBoolean* s){
            const auto t=f->elapsed;
            s->isActive=XR_TRUE;
            if(f->still||f->displaySoak){s->currentState=XR_FALSE;return XR_SUCCESS;}
            if(f->x.menuControls&&!f->manual){
                bool left=i->subactionPath==1;
                auto m=f->fixture;
                if((m==menu||(m==pause&&f->resume))&&_wgetenv(L"RCVR_QA_SETTINGS")&&
                   (m==menu||(t>11.8&&t<13.96))){
                    double phase=t-(m==menu?3.5:12.15);
                    s->currentState=i->action==f->x.secondary&&
                        ((left&&phase>0&&phase<.21)||(!left&&phase>(m==menu?6.:1.2)&&phase<(m==menu?6.25:1.46)));
                    return XR_SUCCESS;
                }
                s->currentState=(f->hudScan&&left&&i->action==f->x.primary&&t>3.32&&t<3.51)||
                    (m==menu&&!left&&((i->action==f->x.primary&&t>7.3&&t<7.5)||
                    (i->action==f->x.secondary&&t>10.1&&t<10.3)))||
                    (m==pause&&left&&i->action==f->x.menuClick&&
                      (f->resume?((t>10.7&&t<10.91)||(t>14.2&&t<14.41)):(t>3.2&&t<3.41)))||
                    (m==heal&&left&&i->action==f->x.primary&&t>2.6&&t<3.48)||
                    (m==sprint&&left&&i->action==f->x.stickClick&&t>2.43&&t<2.58)||
                    (m==wheel&&left&&i->action==f->x.secondary&&t>2.6&&t<2.74);
                return XR_SUCCESS;
            }
            if(f->kit||f->action||f->scan||f->walk){
                const double at=f->kit?t-7.5:t;
                const bool X=f->route ? (t>14.1&&t<14.28) : f->range ? (t>2&&t<2.2) : (f->kit||f->scan)&&((at>1.45&&at<1.63)||(at>(f->sweep?8.7:5.10)&&at<(f->sweep?8.9:5.28)));
                const bool A=f->loot ? ((t>13.7&&t<15.2)||(t>17.9&&t<19.7)) : f->action&&t>3.18&&t<5.55;
                s->currentState=i->action==f->x.primary&&(i->subactionPath==1?X:A);
                return XR_SUCCESS;
            }
            if(f->surface){s->currentState=XR_FALSE;return XR_SUCCESS;}
            if(f->manual){
                // B only. Never toggle the reload mode with Y.
                s->currentState=i->action==f->x.secondary&&i->subactionPath==2&&t>4.25&&t<4.48;
                return XR_SUCCESS;
            }
            s->currentState=f->exercise&&i->action==f->x.secondary&&
                (i->subactionPath==1?(t>1&&t<2.35):(t>9.6&&t<9.83));
            return XR_SUCCESS;
        };
        x.xrGetActionStatePose=[](XrSession,const XrActionStateGetInfo*,XrActionStatePose* s){
            s->isActive=XR_TRUE;return XR_SUCCESS;
        };
        x.xrGetActionStateFloat=[](XrSession,const XrActionStateGetInfo* i,XrActionStateFloat* s){
            s->isActive=XR_TRUE;
            if(f->still||f->displaySoak||(f->settle.enabled&&!f->settle.started)){s->currentState=0;return XR_SUCCESS;}
            s->currentState=.43f*(1+std::sin(f->frame*.044f+(i->subactionPath==1?3.f:0.f)));
            if(f->gun){
                const double t=f->elapsed;
                const bool right=i->subactionPath==2;
                if(f->fixture==spike){
                    s->currentState=right&&t>2.2&&t<7.6?.97f:0.f;
                    return XR_SUCCESS;
                }
                if(f->soak){
                    if(f->volley){
                        // Same draw, head sweep and trigger windows on both maps.
                        // Eight separate trigger presses after the initial draw.
                        const bool pull=(t>1.68&&t<1.98)||(t>4.5&&t<27.&&std::fmod(t-4.5,3.)<.17);
                        s->currentState=right&&(i->action==f->x.trigger?pull:t>2.65)?.98f:0.f;
                        return XR_SUCCESS;
                    }
                    const bool trigger=(f->gun==16&&t>1.68&&t<1.98)||(f->entry?(t>4.3&&t<11.4&&std::fmod(t-4.3,1.08)<.18):f->fight?(t>29.3&&t<36.4&&std::fmod(t-29.3,1.08)<.18):((t>4.65&&t<4.8)||(t>7.72&&t<7.88)));
                    s->currentState=right&&(i->action==f->x.trigger?trigger:t>2.65)?.98f:0.f;
                    return XR_SUCCESS;
                }
                if(f->rack){
                    const bool pistol=f->gun==16;
                    const bool trigger=right ? (pistol&&((t>1.68&&t<1.98)||(t>12.46&&t<12.83))) : (t>8.14&&t<10.);
                    const bool hold=right ? (t>2.65&&(!pistol||t<12.89)) : (t>4.18&&t<7.38);
                    s->currentState=(i->action==f->x.trigger?trigger:hold)?.97f:0.f;
                    return XR_SUCCESS;
                }
                if(!f->officer&&f->gun==16&&right&&(f->surface||f->manual||f->range)&&t<3.12){
                    s->currentState=(i->action==f->x.trigger?(t>1.72&&t<2.17):t>2.02)?.96f:0.f;
                    return XR_SUCCESS;
                }
                if(f->range){
                    // Fixed trigger timings, independent of the scene or scan result.
                    const bool burst=f->loot ? (t>7.25&&t<11.85&&std::fmod(t-7.25,.67)<.20) : (t>7.5&&t<12.5&&std::fmod(t-7.5,.75)<.18);
                    s->currentState=right&&(i->action==f->x.trigger?burst:t>2.65)?.98f:0.f;
                    return XR_SUCCESS;
                }
                if(f->action||f->scan||f->walk){s->currentState=0;return XR_SUCCESS;}
                if(f->kit){
                    const double h=f->gun==17?t:t-3.5;
                    const bool pull=h>1.87&&h<2.58;
                    const bool hold=(t>2.20&&t<4.25)||t>5.70;
                    s->currentState=right&&(i->action==f->x.trigger?pull:hold)?.96f:0.f;
                    return XR_SUCCESS;
                }
                if(f->crossDraw&&t>11.30){
                    // Stay in the left hand after the handoff, return the
                    // same pistol to the right hip and fire after drawing.
                    const bool held=t<14.55||t>16.91;
                    s->currentState=!right&&(i->action==f->x.trigger?(t>18.49&&t<18.7):held)?.97f:0.f;
                    return XR_SUCCESS;
                }
                if(f->surface){
                    const bool hold=right ? (t>(f->officer?1.32:2.65)&&(t<10.15||t>11.8)) :
                        ((t>4.5&&t<6.45)||(t>7.15&&t<8.8)||(t>9.45&&t<13.75));
                    const bool pull=(!right&&t>10.9&&t<11.09)||(right&&t>3.64&&t<3.81);
                    s->currentState=(i->action==f->x.trigger?pull:hold)?.97f:0.f;
                    return XR_SUCCESS;
                }
                if(f->manual){
                    const bool pull=right?((t>3.35&&t<3.51)||(t>12.9&&t<13.06)):
                                          ((t>5.52&&t<8.5)||(t>9.9&&t<11.0));
                    if(i->action==f->x.trigger)s->currentState=pull?.91f:0.f;
                    else if(f->officer)s->currentState=(right?((t>1.3&&t<14.55)||t>16.91):(t>9.87&&t<11.06))?.98f:0.f;
                    else s->currentState=right&&t>2.65?.98f:0.f;
                    return XR_SUCCESS;
                }
                if(i->action==f->x.trigger)
                    s->currentState=f->exercise&&right&&((t>4.65&&t<4.81)||(t>13.7&&t<13.86))?.91f:0.f;
                else s->currentState=(right?t>2.65:(t>6.05&&t<8.95))?.98f:0.f;
            }
            return XR_SUCCESS;
        };
        x.xrGetActionStateVector2f=[](XrSession,const XrActionStateGetInfo* i,XrActionStateVector2f* s){
            if(f->still||f->impact||f->displaySoak){s->isActive=XR_TRUE;s->currentState={};return XR_SUCCESS;}
            if(f->x.menuControls&&!f->soak){
                const double t=f->elapsed;
                s->isActive=XR_TRUE;
                s->currentState={};
                if(f->fixture==spike&&i->subactionPath==2&&t>3.1&&t<3.45)s->currentState.y=.94f;
                if(i->subactionPath==1){
                    if(f->fixture==menu&&t>2&&t<7){
                        // Navigate to Play at the measured 16:9 position with
                        // synthetic stick input. No window messages in fixture.
                        HWND w=GetForegroundWindow();POINT p{};RECT r{};
                        if(w&&GetClientRect(w,&r)&&GetCursorPos(&p)&&ScreenToClient(w,&p)){
                            float dx=.109f*r.right-p.x,dy=.498f*r.bottom-p.y;
                            float len=std::sqrt(dx*dx+dy*dy);
                            if(len>5){
                                float amp=std::min(.96f,.32f+len*3.f/r.bottom);
                                s->currentState={amp*dx/len,-amp*dy/len};
                            }
                        }
                    }
                    if(f->fixture==sprint&&t>1.8&&t<3.85)s->currentState.y=1;
                    if(f->fixture==feet&&t>3.3&&t<7.2)s->currentState.y=.92f;
                }
                return XR_SUCCESS;
            }
            if(f->route||f->range||f->peek){
                // Save 16, starting yaw zero. Pauses separate the stair landings.
                // No reads or writes to game coordinates, actor state or inventory.
                const double t=f->elapsed;
                s->isActive=XR_TRUE;
                s->currentState={};
                if(i->subactionPath!=1)return XR_SUCCESS;
                if(f->route&&_wgetenv(L"RCVR_QA_PATH")){
                    if(t>1.55&&t<1.87)s->currentState={0,1};
                    if(t>2.3&&t<6.12)s->currentState={1,0};
                    if(t>6.49&&t<7.36)s->currentState={0,-1};
                    if(t>7.72&&t<11.38)s->currentState={-1,0};
                    if(t>11.8&&t<13.7)s->currentState={0,1};
                    if(t>14.1&&t<14.89)s->currentState={1,0};
                    return XR_SUCCESS;
                }
                if(f->salvo){
                    // No locomotion in the stationary gun test.
                    return XR_SUCCESS;
                }else if(f->peek){
                    if(t>2.65&&t<4.2)s->currentState={1,0};
                    if(t>6.1&&t<7.65)s->currentState={-1,0};
                }else if(f->loot){
                    // Timed sidestep from the upper landing, then a short advance.
                    if(t>1.6&&t<7.34)s->currentState={1,0};
                    if(t>8.3&&t<11.95)s->currentState={0,1};
                    if(t>15.5&&t<16.45)s->currentState={0,1};
                }else if(f->range){
                    if(t>1.6&&t<6.88)s->currentState={1,0};
                    if(t>7.2&&t<10.6)s->currentState={0,1};
                }else if(t>1.6&&t<5.29)s->currentState={0,1};
                else if(t>5.7&&t<8.76)s->currentState={1,0};
                else if(t>9.2&&t<10.04)s->currentState={0,-1};
                else if(t>10.41&&t<13.91)s->currentState={-1,-.05f};
                else if(t>14.37&&t<15.2)s->currentState={0,1};
                else if(t>15.58&&t<17.11)s->currentState={.59f,1};
                return XR_SUCCESS;
            }
            if(f->soak){
                s->isActive=XR_TRUE;
                s->currentState={};
                if(f->fight&&i->subactionPath==1){
                    // One uninterrupted approach to the upper landing from
                    // VR 16. Timed controller actions only, no game writes.
                    const double h=f->elapsed;
                    if(f->factory){
                        // UB checkpoint 26, facing the open factory exit.
                        // Move out through the door before the first volley.
                        if(h>2.0&&h<5.55)s->currentState={0,1};
                        return XR_SUCCESS;
                    }
                    if(f->entry){
                        // RC16 on the upper landing. Back away from the wall
                        // before strafing into the room under enemy fire.
                        static const bool retreat=_wgetenv(L"RCVR_QA_LANDING_EXIT")!=nullptr;
                        if(retreat&&h>1.55&&h<2.32)s->currentState={0,-1};
                        if(h>2.7&&h<6.42)s->currentState={1,0};
                        if(h>6.7&&h<9.96)s->currentState={0,1};
                        return XR_SUCCESS;
                    }
                    if(h>2.7&&h<8.5)s->currentState={0,1};
                    if(h>8.9&&h<12.72)s->currentState={1,0};
                    if(h>13.09&&h<13.96)s->currentState={0,-1};
                    if(h>14.32&&h<17.98)s->currentState={-1,0};
                    if(h>18.4&&h<20.3)s->currentState={0,1};
                    if(h>20.7&&h<21.49)s->currentState={1,0};
                    if(f->landing){
                        // RC 16, turn into the upper corridor before
                        // reaching the wall. Keep the original route as a
                        // separate control for earlier measurements.
                        if(h>22.0&&h<23.07)s->currentState={0,1};
                        if(h>23.4&&h<26.28)s->currentState={1,0};
                        if(h>26.52&&h<27.20)s->currentState={-.20f,1};
                        if(h>27.7&&h<31.42)s->currentState={1,0};
                        if(h>31.7&&h<34.96)s->currentState={0,1};
                        return XR_SUCCESS;
                    }
                    if(h>22.0&&h<24.45)s->currentState={0,1};
                    if(h>24.9&&h<30.53)s->currentState={1,0};
                    if(h>30.8&&h<34.3)s->currentState={0,1};
                    return XR_SUCCESS;
                }
                if(i->subactionPath==1&&f->elapsed>3.64&&f->elapsed<6.9)
                    s->currentState.x=f->elapsed<5.27?.56f:-.56f;
                return XR_SUCCESS;
            }
            s->isActive=f->walk?XR_TRUE:XR_FALSE;
            s->currentState={};
            if(f->walk&&f->elapsed>1.45&&f->elapsed<1.45+f->millis*.001){
                s->currentState=i->subactionPath==1?XrVector2f{f->rightward*.01f,f->forward*.01f}:XrVector2f{f->turn*.01f,0};
            }
            return XR_SUCCESS;
        };
        x.xrLocateSpace=[](XrSpace space,XrSpace base,XrTime time,XrSpaceLocation* loc){
            EXPECT(base==f->x.local&&time==f->now&&f->phase==2);
            loc->pose=head();
            if(f->still||f->displaySoak){
                if(space!=f->x.view){
                    const bool left=space==f->x.controllers[0]||space==f->x.pointers[0];
                    loc->pose.position={left?-.27f:.27f,-.48f,-.23f};
                }
                loc->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT|
                    XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
                return XR_SUCCESS;
            }
            if(space!=f->x.view){
                float sign=(space==f->x.controllers[0]||space==f->x.pointers[0])?-1.f:1.f;
                loc->pose.position={.21f*sign,-.22f+sign*.085f*std::sin(f->frame*.025f),-.44f};
                if(f->gun){
                    const double t=f->elapsed;
                    const float support=float(std::clamp(std::min((t-5.0)*1.5,(9.55-t)*2.),0.,1.));
                    const float x=.115f+.055f*std::sin(float(t*1.6));
                    const XrVector3f right{x,-.18f,-.41f};
                    const XrVector3f assist=f->gun==16?XrVector3f{x-.025f,-.30f,-.41f}:XrVector3f{x-.04f,-.19f,-.76f};
                    loc->pose.position=sign>0?right:XrVector3f{-.25f+support*(assist.x+.25f),
                        -.31f+support*(assist.y+.31f),-.32f+support*(assist.z+.32f)};
                    float a=space==f->x.controllers[0]||space==f->x.controllers[1]?.34906585f:0.f;
                    // Offset the muzzle from the flat game's forward axis.
                    // Opposite signs on the two pulls catch head-locked shots.
                    if(f->salvo)a-=.051f;
                    const float b=f->salvo ? -.245f-.063f*std::sin(float((t-8.3)*1.25)) : f->loot ? .035f*std::sin(float(t*3.1)) : .08726646f*std::sin(float(t*.34906585));
                    loc->pose.orientation={std::sin(a)*std::cos(b),std::cos(a)*std::sin(b),
                                           -std::sin(a)*std::sin(b),std::cos(a)*std::cos(b)};
                    if(f->kit||f->action||(f->scan&&!f->range)||f->walk){
                        loc->pose.position=sign>0?(f->kit?kitHand(f->gun,t):XrVector3f{.25f,-.35f,-.30f}):
                                                  XrVector3f{-.23f,-.31f,-.34f};
                        loc->pose.orientation={std::sin(a),0,0,std::cos(a)};
                    }
                    if(f->manual){
                        loc->pose.position=manualHand(f->gun,sign>0,t);
                        if(sign<0){
                            // Keep the pickup near the moving left collar
                            // even on rigs whose mesh forward is not +X.
                            const float follow=float(std::clamp(std::min((t-4.45)/.8,(6.35-t)/.5),0.,1.));
                            const auto h=head();
                            loc->pose.position.x+=follow*h.position.x;
                            loc->pose.position.y+=follow*h.position.y;
                        }
                        // Keep the relative insertion pose exact while the pair
                        // follows 4 mm of common breathing motion. A stationary
                        // Unreal transform can return "did not move".
                        loc->pose.position.x+=.004f*std::sin(float(4.3*t));
                        loc->pose.position.y+=.004f*std::cos(float(4.3*t));
                        loc->pose.orientation={std::sin(a),0,0,std::cos(a)};
                    }
                    if(f->surface){
                        // Under, over, side, transfer weight, take back the trigger grip.
                        const bool pistol=f->gun==16;
                        const float u=float(std::clamp((t-6.50)/.55,0.,1.));
                        const float v=float(std::clamp((t-8.82)/.51,0.,1.));
                        const float wave=.044f*float(std::clamp(std::min((t-10.18)/.5,(11.68-t)/.55),0.,1.));
                        const float sway=.013f*std::sin(float(4*t));
                        const float aX=pistol?.055f:.015f;
                        XrVector3f h={.08f,-.175f,-.315f};
                        if(sign<0){
                            h.x=aX+sway-v*.043f-wave;
                            h.y=-.175f+(pistol?-.108f:-.035f)+u*(pistol?.207f:.145f)-v*.057f+wave;
                            h.z=-.315f-(pistol?.043f+u*.129f:.31f+u*.025f-v*.075f);
                            // Optional inserted-magazine fixture. Try a low box grip,
                            // the fore-end and then the original transfer motion.
                            static const int mag=_wgetenv(L"RCVR_QA_MAG_HAND")?_wtoi(_wgetenv(L"RCVR_QA_MAG_HAND")):0;
                            if(!pistol&&mag&&t>3.9&&t<6.7){
                                const float drift=.012f*std::sin(float(4*t));
                                h={.021f+drift,-.269f,-.315f-.01f*mag};
                            }
                            // An off-hand holding the barrel can carry it but not fire.
                            // Move to the trigger grip before squeezing in the firing test.
                            static const bool pass=_wgetenv(L"RCVR_QA_PASS")!=nullptr;
                            if(pass && t>=8.83){
                                const float f=float(std::clamp((t-8.83)/.52,0.,1.));
                                h.x+=(.034f-h.x)*f;
                                h.y+=(-.175f-h.y)*f;
                                h.z+=(-.315f-h.z)*f;
                                h.x-=.132f*float(std::clamp(std::min((t-10.23)/.42,(11.72-t)/.46),0.,1.));
                            }
                        }
                        loc->pose.position=h;
                        loc->pose.orientation={std::sin(a),0,0,std::cos(a)};
                    }
                    if(f->rack){
                        const auto ramp=[t](double t0,double t1,double ease){
                            return float(std::clamp(std::min((t-t0)/ease,(t1-t)/ease),0.,1.));
                        };
                        const bool pistol=f->gun==16;
                        const float hip=pistol?std::max(ramp(1.05,3.38,.57),ramp(11.45,14.22,.64)):0;
                        XrVector3f hand{.08f+.22f*hip,-.185f-.565f*hip,-.315f+.35f*hip};
                        if(sign<0){
                            // Two short, bounded test gestures. No fire input.
                            const float back=.032f*ramp(4.49,5.35,.27)+.095f*ramp(5.68,6.95,.49)+.092f*ramp(8.43,9.86,.47);
                            const float reach=ramp(3.43,10.94,.56);
                            hand={-.24f+reach*(pistol?.264f:.317f),-.31f+reach*(pistol?.221f:.206f),
                                  -.24f+reach*(pistol?-.201f:-.277f)+back};
                        }
                        loc->pose.position=hand;
                    }
                    if(f->fixture==spike&&sign>0){
                        // Side profile exposes a tip otherwise occluded by the fist.
                        const float angle=.55f*std::clamp(float(t-3.4),0.f,1.f);
                        loc->pose.position={.195f,-.108f,-.42f};
                        loc->pose.orientation={std::sin(a)*std::cos(angle),std::cos(a)*std::sin(angle),
                                               -std::sin(a)*std::sin(angle),std::cos(a)*std::cos(angle)};
                    }
                    if(f->officer&&f->surface){
                        // Inspect the service sidearm in profile, in support
                        // and in the opposite hand after the handoff.
                        const auto span=[&](double l,double h){return float(std::clamp(std::min((t-l)/.38,(h-t)/.38),0.,1.));};
                        const float angle=1.16f*span(2.40,4.35)-.76f*span(4.65,6.42)-.95f*span(9.92,10.96);
                        const float cy=std::cos(angle),sy=std::sin(angle);
                        auto& v=loc->pose.position;
                        if(sign<0&&t>6.70&&t<8.85)v={.026f,-.265f,-.353f};
                        const float x=v.x-.08f,z=v.z+.315f;
                        v.x=.08f+cy*x+sy*z;
                        v.z=-.315f-sy*x+cy*z;
                        const float c=std::cos(angle*.5f),sn=std::sin(angle*.5f);
                        loc->pose.orientation={c*std::sin(a),sn*std::cos(a),-sn*std::sin(a),c*std::cos(a)};
                    }
                    if(f->crossDraw&&sign>0&&t>11.30){
                        auto& v=loc->pose.position;
                        const float k=float(std::clamp((t-11.30)/.5,0.,1.));
                        v.x+=(.48f-v.x)*k;
                    }
                    if(f->officer&&(f->crossDraw?sign<0:sign>0)){
                        auto& v=loc->pose.position;
                        const float k=float(std::clamp(std::min((t-13.35)/.8,(15.16-t)/.52),0.,1.)+
                                            std::clamp(std::min((t-16.05)/.60,(17.95-t)/.72),0.,1.));
                        v={v.x+(.235f-v.x)*k,v.y+(-.61f-v.y)*k,v.z+(.055f-v.z)*k};
                        // Clear the sight line to the parked SIG while looking down.
                        if(t>15.16&&t<16.05){
                            const float r=float(std::clamp(std::min((t-15.16)/.30,(16.05-t)/.26),0.,1.));
                            v={v.x+(.55f-v.x)*r,v.y+(-.08f-v.y)*r,v.z+(.03f-v.z)*r};
                        }
                    }
                    if(!f->officer&&f->gun==16&&sign>0&&(f->surface||f->manual||f->range)&&t<3.12){
                        auto& v=loc->pose.position;
                        const float k=float(std::clamp(std::min((t-1.10)/.48,(3.12-t)/.72),0.,1.));
                        v={v.x+(.30f-v.x)*k,v.y+(-.75f-v.y)*k,v.z+(.035f-v.z)*k};
                    }
                }
            }
            if((f->surface||f->manual)&&f->gun==17&&(space==f->x.controllers[1]||space==f->x.pointers[1])){
                auto& v=loc->pose.position;
                const float k=float(std::clamp(std::min((f->elapsed-1.6)/.62,(3.45-f->elapsed)/.58),0.,1.));
                v={v.x+(.23f-v.x)*k,v.y+(-.12f-v.y)*k,v.z+(.18f-v.z)*k};
            }
            if(f->impact&&space!=f->x.view&&f->elapsed>3.5){
                // Fix the HMD and both hands. Aim to one side of the door
                // for a reproducible burst against the corridor wall.
                const bool left=space==f->x.controllers[0]||space==f->x.pointers[0];
                loc->pose.position=left?XrVector3f{-.25f,-.41f,-.25f}:XrVector3f{.155f,-.22f,-.39f};
                float a=(space==f->x.controllers[0]||space==f->x.controllers[1])?.34906585f:0.f;
                static const float y=_wgetenv(L"RCVR_QA_PLASTER")?.097f:-.076f;
                loc->pose.orientation={std::sin(a)*std::cos(y),std::cos(a)*std::sin(y),
                                      -std::sin(a)*std::sin(y),std::cos(a)*std::cos(y)};
            }
            if(f->wall&&space!=f->x.view){
                // Exercise both open palms at the wall after locomotion
                // stops. No attack, grip, aim assistance or actor teleport.
                float sign=(space==f->x.controllers[0]||space==f->x.pointers[0])?-1.f:1.f;
                const float end=float(f->elapsed-1.6-f->millis*.001);
                const float reach=std::clamp(std::min(end,3.0f-end)*1.5f,0.f,1.f);
                loc->pose.position={sign*(.14f+reach*.56f),-.29f+.12f*std::sin(end*3.f),-.25f};
                loc->pose.orientation={.34202f,0,0,.939693f};
            }
            loc->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
            // Short loss of the primary grip while the other hand carries a magazine.
            if(f->gapTest&&space==f->x.controllers[1]&&f->elapsed>6.36&&f->elapsed<6.43)return XR_SUCCESS;
            if(f->soak&&space==f->x.controllers[0]&&f->elapsed>4.0&&f->elapsed<5.3)return XR_SUCCESS;
            if(f->soak&&space==f->x.controllers[1]&&f->elapsed>5.85&&f->elapsed<5.91)return XR_SUCCESS;
            if(f->exercise&&(space==f->x.view||!(f->fixture==menu||(f->fixture==feet&&f->elapsed>7.4&&f->elapsed<9))))loc->locationFlags|=XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            return XR_SUCCESS;
        };
        x.xrLocateViews=[](XrSession,const XrViewLocateInfo* info,XrViewState* state,uint32_t cap,
                            uint32_t* n,XrView* views){
            EXPECT(info->space==f->x.local&&info->displayTime==f->now&&cap==2);
            state->viewStateFlags=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
            *n=2;
            for(int i=0;i<2;++i){
                views[i].pose=eyePose(i);
                views[i].fov=i&&!_wgetenv(L"RCVR_QA_TWIN")?XrFovf{-.81f,.72f,.71f,-.78f}:XrFovf{-.72f,.81f,.71f,-.78f};
            }
            return XR_SUCCESS;
        };
        x.xrWaitFrame=[](XrSession,const XrFrameWaitInfo*,XrFrameState* state){
            EXPECT(f->phase==0);
            if(!f->pace)Sleep(12);
            else{
                const auto now=Clock::now();
                f->deadline=std::max(now,f->deadline+std::chrono::nanoseconds(f->interval));
                LARGE_INTEGER delta{};
                delta.QuadPart=-std::max(1LL,(long long)std::chrono::duration_cast<std::chrono::nanoseconds>(f->deadline-now).count()/100);
                EXPECT(SetWaitableTimer(f->pace,&delta,0,nullptr,nullptr,FALSE));
                EXPECT(WaitForSingleObject(f->pace,1000)==WAIT_OBJECT_0);
            }
            ++f->frame;f->phase=1;
            auto t=Clock::now();
            f->now=std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
            auto& gate=f->settle;
            f->elapsed=gate.enabled?(gate.started?(f->now-gate.started)*1e-9:0.):
                std::chrono::duration<double>(t-f->start).count();
            if(f->rack)host::tests::rackTime=f->elapsed;
            f->trace.push_back({eyePose(0).position.x,f->now});
            state->predictedDisplayTime=f->now;
            state->predictedDisplayPeriod=f->interval;
            state->shouldRender=true;
            gate.timedOut=gate.enabled&&!gate.started&&t-f->start>std::chrono::seconds(Settle::limitSeconds);
            if(gate.enabled?(gate.started?f->elapsed>f->testSeconds:gate.timedOut):
                t-f->start>std::chrono::seconds(f->testSeconds))SetEvent(f->event);
            return XR_SUCCESS;
        };
        static const auto expectedFamily=gameFile(L"ub",file)?FamilyOptics::Model::unfinishedBusiness:
                                                               FamilyOptics::Model::rogueCity;
        x.xrEndFrame=[](XrSession,const XrFrameEndInfo* info){
            EXPECT(f->phase==2&&info->displayTime==f->now&&f->acquired==f->released);
            f->phase=0;
            const XrTime submitted=f->familyQA?
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count():0;
            if(f->fixture==pause&&info->layerCount&&
               (f->resume?(f->elapsed>12.0&&f->elapsed<13.9):f->elapsed>5.0)){
                EXPECT(info->layers[0]->type==XR_TYPE_COMPOSITION_LAYER_QUAD);
                ++f->pauseQuads;
            }
            if(!info->layerCount||info->layers[0]->type==XR_TYPE_COMPOSITION_LAYER_QUAD){
                f->familyEvent(submitted,FamilyDelivery::none);
                if(f->settle.enabled&&!f->settle.started)f->settle.first=f->settle.latest=0;
                return XR_SUCCESS;
            }
            EXPECT(info->layers[0]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
            const auto& layer=*reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[0]);
            EXPECT(layer.viewCount==2&&layer.space==f->x.local);
            auto& a=layer.views[0];auto& b=layer.views[1];
            EXPECT(a.subImage.swapchain==b.subImage.swapchain&&a.subImage.swapchain);
            auto l=a.subImage.imageRect,r=b.subImage.imageRect;
            EXPECT(l.extent.width>160&&l.extent.height>160&&l.offset.x+l.extent.width<=r.offset.x);
            float dx=b.pose.position.x-a.pose.position.x,dz=b.pose.position.z-a.pose.position.z;
            EXPECT(dx>0&&std::abs(std::sqrt(dx*dx+dz*dz)-.064f)<1e-6f);
            if(f->familyQA){
                const XrRect2Di rect[]={l,r};
                PairInfo expected;
                EXPECT(FamilyOptics::crop(expectedFamily,expected,r.offset.x+r.extent.width,
                                          l.offset.y+l.extent.height,rect));
                EXPECT(!std::memcmp(&a.fov,&expected.eyes[0].fov,sizeof(XrFovf))&&
                       !std::memcmp(&b.fov,&expected.eyes[1].fov,sizeof(XrFovf)));
            }else EXPECT(a.fov.angleLeft==-.72f&&b.fov.angleLeft==(_wgetenv(L"RCVR_QA_TWIN")?-.72f:-.81f));
            auto& gate=f->settle;
            const auto* pair=reinterpret_cast<FakeSwap*>(b.subImage.swapchain);
            // Count releases of this stereo surface only. A wrist panel
            // or spectator update must not turn a held pair into a new one.
            const int image=f->familyQA?pair->lastRelease:f->released;
            const bool released=f->lastImage!=image;
            const auto kind=f->familyQA?f->familyCounter.classify(released,f->predictedSubmission,
                StereoFeed::measuredPoseTime,f->now):FamilyDelivery::none;
            const bool fresh=f->familyQA?kind==FamilyDelivery::real:released&&!f->predictedSubmission;
            if(f->familyQA&&StereoFeed::measuredHold){
                EXPECT(!released&&!f->predictedSubmission&&kind==FamilyDelivery::repeat);
                EXPECT(StereoFeed::measuredPoseTime==f->familyCounter.accepted);
                for(int eye=0;eye<2;++eye){
                    const auto& last=f->releasedViews[eye];
                    const auto& view=layer.views[eye];
                    EXPECT(last.subImage.swapchain==view.subImage.swapchain);
                    EXPECT(!std::memcmp(&last.pose,&view.pose,sizeof(view.pose)));
                    EXPECT(!std::memcmp(&last.fov,&view.fov,sizeof(view.fov)));
                    EXPECT(!std::memcmp(&last.subImage.imageRect,&view.subImage.imageRect,sizeof(view.subImage.imageRect)));
                }
            }
            if(f->familyQA&&released){f->releasedViews[0]=a;f->releasedViews[1]=b;}
            if(gate.enabled){
                // Check the actual submitted stereo surface, not the requested
                // resolution. Family excludes only the metadata band on top.
                bool full=pair->width>=gate.width&&pair->height>=gate.height;
                if(gate.family){
                    const int w=int(gate.width/2);
                    const int h=int(gate.height)-int(std::lround(gate.height*FamilyOptics::topGuard));
                    full=full&&l.extent.width>=w&&r.extent.width>=w&&l.extent.height>=h&&r.extent.height>=h;
                }
                if(!gate.accept(f->now,full,fresh)){
                    f->familyEvent(submitted,FamilyDelivery::none);
                    f->lastImage=image;
                    f->previousPose=a.pose;
                    if(gate.started==f->now){
                        const auto origin=std::chrono::duration_cast<std::chrono::nanoseconds>(f->start.time_since_epoch()).count();
                        std::printf("QA settled prep_ms=%.1f surface=%ux%u eye=%dx%d small=%u window_s=%d\n",
                            (gate.started-origin)*1e-6,pair->width,pair->height,r.extent.width,r.extent.height,gate.small,f->testSeconds);
                        std::fflush(stdout);
                    }
                    return XR_SUCCESS;
                }
            }
            f->familyEvent(submitted,kind);
            const auto middle=(a.pose.position.x+b.pose.position.x)*.5f;
            f->minX=std::min(f->minX,middle);
            f->maxX=std::max(f->maxX,middle);
            const auto yaw=std::asin(a.pose.orientation.y)*2;
            f->minYaw=std::min(f->minYaw,yaw);f->maxYaw=std::max(f->maxYaw,yaw);
            ++f->projections;
            if(f->settle.enabled&&f->inContact()){
                ++f->contactProjections;
                if(!fresh||(!f->familyQA&&!std::memcmp(&a.pose,&f->previousPose,sizeof(a.pose))))
                    ++f->contactMissed;
            }
            if(released){
                if(f->resume&&f->elapsed>15.0)++f->resumeFrames;
                ++f->distinct;f->lastImage=image;
                if(f->still||f->impact){
                    f->captureStill(pair->buffers[(pair->images-1)%2].p,r);
                    if(f->captured==f->stillCount)SetEvent(f->event);
                    return XR_SUCCESS;
                }
                const bool measuring=gate.enabled||f->elapsed>=2.0;
                if(measuring)f->arrivals.push_back(f->elapsed);
                // Older transports only have the scripted pose sweep. Family
                // has an exact source time even on a stationary headset.
                if(f->familyQA?!fresh:!std::memcmp(&a.pose,&f->previousPose,sizeof(a.pose)))++f->samePose;
                else { f->previousPose=a.pose; f->samePose=0; }
                if(!f->samePose)++f->realCount;
                else if(f->predictedSubmission)++f->predictionCount;
                else if(!f->familyQA||kind==FamilyDelivery::restore)++f->restoredCount;
                if(measuring){
                    if(!f->samePose)f->actualPairs.push_back(f->elapsed);
                    if(!f->samePose||f->predictedSubmission)f->withPrediction.push_back(f->elapsed);
                    if(f->loadSweep&&f->elapsed>=9.*(f->loadRound+1)){
                        std::printf("QA round=%u at=%.3f\n",++f->loadRound,f->elapsed);
                        std::fflush(stdout);
                    }
                }
                // Optional one-shot inspection of the *submitted* right eye,
                // downstream of the colour / detail shader, not the spectator.
                // Exclude readback runs from performance measurements.
                static const int checkMs=_wgetenv(L"RCVR_QA_EYE_MS")?_wtoi(_wgetenv(L"RCVR_QA_EYE_MS")):0;
                static bool saved=false;
                static size_t sample=0;
                static constexpr double times[]={3.7,7.77,10.43,15.77,18.9};
                static constexpr double grips[]={3.24,5.50,7.76,10.49,12.76};
                const bool preview=f->officer&&sample<5&&f->elapsed>=(f->surface&&!f->crossDraw?grips:times)[sample];
                if(preview||(checkMs>0&&!saved&&f->elapsed*1000>=checkMs)){
                    saved=true;
                    auto* tex=pair->buffers[(pair->images-1)%2].p;
                    D3D11_TEXTURE2D_DESC desc{};tex->GetDesc(&desc);
                    const auto pixels=tests::read(f->x.gfx,tex);
                    const auto cw=r.extent.width,ch=r.extent.height;
                    EXPECT(r.offset.x>=0&&r.offset.y>=0&&r.offset.x+cw<=int(desc.Width)&&r.offset.y+ch<=int(desc.Height));
                    tests::Pixels eye(cw*ch);
                    for(int j=0;j<ch;++j)
                        std::copy_n(&pixels[(r.offset.y+j)*desc.Width+r.offset.x],cw,&eye[j*cw]);
                    if(preview){
                        wchar_t filename[96];
                        std::swprintf(filename,96,L".qa/native24/officer-%u.bmp",unsigned(sample++));
                        tests::bmp(filename,eye,cw,ch);
                    }else tests::bmp(L".qa/native16/submitted.bmp",eye,cw,ch);
                    const auto lw=l.extent.width,lh=l.extent.height;
                    EXPECT(l.offset.x>=0&&l.offset.y>=0&&l.offset.x+lw<=int(desc.Width)&&l.offset.y+lh<=int(desc.Height));
                    tests::Pixels left(lw*lh);
                    for(int j=0;j<lh;++j)
                        std::copy_n(&pixels[(l.offset.y+j)*desc.Width+l.offset.x],lw,&left[j*lw]);
                    if(!preview)tests::bmp(L".qa/native16/submitted-left.bmp",left,lw,lh);
                    std::printf("QA submitted %dx%d at %.3f\n",cw,ch,f->elapsed);
                }
                for(auto it=f->trace.rbegin();it!=f->trace.rend();++it){
                    // The family camera is made from the head quaternion,
                    // normalized by the rig. Match the exact input time
                    // and allow rounding of the 32 mm eye offset.
                    const bool family=f->familyQA;
                    if(family?it->second==StereoFeed::measuredPoseTime:it->first==a.pose.position.x){
                        if(family)EXPECT(std::abs(it->first-a.pose.position.x)<1.e-7f);
                        f->ages.push_back(int((f->now-it->second)/1000));
                        if(measuring&&f->inContact()&&!f->samePose&&!f->predictedSubmission)
                            f->contactAges.push_back(f->ages.back());
                        if(measuring&&(!family||fresh))f->sourceTimes.push_back(it->second*1e-9);
                        break;
                    }
                }
            }
            return XR_SUCCESS;
        };
        // Test the complete Lua -> local pipe -> XR action routing in-game.
        // This fixture never attaches a runtime or drives physical motors.
        static unsigned pulses[2],strong[2];
        x.vibration=reinterpret_cast<XrAction>(uintptr_t(42));
        x.xrApplyHapticFeedback=[](XrSession,const XrHapticActionInfo* info,const XrHapticBaseHeader* header){
            const auto& p=*reinterpret_cast<const XrHapticVibration*>(header);
            const auto i=info->subactionPath-1;
            if(i>1||p.amplitude<=0||p.amplitude>1||p.duration<=0||p.duration>40000000)fail("bad pulse");
            ++pulses[i];
            if(p.amplitude>=.60f)++strong[i];
            return XR_SUCCESS;
        };
        x.xrStopHapticFeedback=[](XrSession,const XrHapticActionInfo*){return XR_SUCCESS;};
        unsigned policy=1;
        if(const auto key=_wgetenv(L"RCVR_QA_PROFILE")){
            if(!wcscmp(key,L"old"))policy=0;
            else if(!wcscmp(key,L"lite"))policy=2;
            else if(!wcscmp(key,L"cadence"))policy=3;
            else if(wcscmp(key,L"fast"))fail("invalid QA profile");
        }
        const bool direct=!_wgetenv(L"RCVR_QA_WGC")&&mode!=L"--baseline"&&mode!=L"--window";
        std::printf("QA policy=%u direct=%d\n",policy,int(direct));
        const unsigned resolution=pathTest||(settle.family&&!automatic)?100:
            automatic?(_wgetenv(L"RCVR_QA_PLUS")?110:_wgetenv(L"RCVR_QA_DETAIL")?125:
                _wgetenv(L"RCVR_QA_FULL")||settle.family?100:0):
            mode==L"--fast"?1280:mode==L"--high"?1792:(mode==L"--supersoak17"||mode==L"--super")?2560:
            (soak||mode==L"--ultra")?2048:1536;
        const bool probe=_wgetenv(L"RCVR_QA_EYES")!=nullptr;
        const bool raw=_wgetenv(L"RCVR_QA_DIRECT_EYES")!=nullptr;
        if(settle.enabled){
            // Legacy Direct uses two offscreen targets. Packed modes resize
            // the game window instead. Compare the size before optical trims.
            const auto plan=VrWindow::choose((resolution==110||resolution==125)&&!raw?100:resolution,x);
            if(settle.family){
                const auto full=VrWindow::familyTarget(x.eyes[0].recommendedImageRectWidth,
                                                        x.eyes[0].recommendedImageRectHeight,gameFile(L"rc",file));
                settle.width=UINT(full.cx);settle.height=UINT(full.cy);
            }else if(direct&&policy&&(raw||probe)){
                settle.width=2*plan.w;settle.height=plan.h;
            }else{
                settle.width=UINT(plan.window.cx);settle.height=UINT(plan.window.cy);
            }
            if(!settle.width||!settle.height)fail("Missing QA target dimensions");
            std::printf("QA settle target=%ux%u stable_ms=600 timeout_s=%d\n",settle.width,settle.height,Settle::limitSeconds);
        }
        if(familyQA)familyWindow.events.reserve(size_t(testSeconds)*130);
        start=Clock::now();
        session(x,stop,file,true,direct,mode!=L"--baseline"&&mode!=L"--direct-full",
            resolution,policy,!_wgetenv(L"RCVR_QA_SPATIAL"),probe,raw,{},false,&predictedSubmission);
        if(settle.enabled){
            std::printf("QA settle result=%s small=%u after_start=%u measured_s=%.3f\n",
                !settle.started?"timeout":settle.regressed?"size_changed":"ready",
                settle.small,settle.regressed,elapsed);
        }
        auto cadence=[](const char* name,const std::vector<double>& times){
            if(times.size()<4)return;
            std::vector<double> gaps;
            for(size_t i=1;i<times.size();++i)gaps.push_back((times[i]-times[i-1])*1000);
            std::sort(gaps.begin(),gaps.end());
            std::printf("QA %s rate=%.2f dt50=%.2f dt95=%.2f max=%.2f n=%zu\n",name,
                double(gaps.size())/(times.back()-times.front()),gaps[gaps.size()/2],
                gaps[gaps.size()*95/100],gaps.back(),times.size());
        };
        std::printf("QA pulses L=%u R=%u strongL=%u strongR=%u\n",pulses[0],pulses[1],strong[0],strong[1]);
        cadence("arrival",arrivals);cadence("source",sourceTimes);
        if(loadSweep){
            for(unsigned i=0;i<12;++i){
                std::vector<double> samples;
                for(auto at:actualPairs)if(at>=i*9.+2. && at<(i+1)*9.)samples.push_back(at);
                std::printf("QA view=%u fresh=%zu seconds=7\n",i,samples.size());
                cadence("view",samples);
            }
        }
        if((automatic||settle.enabled)&&(familyQA||(!_wgetenv(L"RCVR_QA_TWIN")&&!_wgetenv(L"RCVR_QA_BRAWL")))&&!impact&&!still){
            cadence("actual",actualPairs);cadence("withPrediction",withPrediction);
            std::printf("QA release counts actual=%u prediction=%u restored=%u\n",realCount,predictionCount,restoredCount);
        }
        if(fight){
            auto encounter=[&](const std::vector<double>& all,const char* label){
                std::vector<double> active;
                for(auto at:all)if(at>=(entry?4.3:29.3)&&at<=(entry?11.4:36.4))active.push_back(at);
                cadence(label,active);
            };
            encounter(actualPairs,"contact");encounter(withPrediction,"contactWithPrediction");
            if(settle.enabled&&contactProjections&&contactAges.size()>=4){
                std::sort(contactAges.begin(),contactAges.end());
                const auto n=contactAges.size();
                std::printf("QA combat projections=%u missed=%u matched=%zu age50=%.2f age95=%.2f\n",
                    contactProjections,contactMissed,n,contactAges[n/2]*.001,contactAges[n*95/100]*.001);
            }
        }
        if(familyQA&&!still&&!impact&&(!settle.enabled||settle.started)){
            familyWindow.print("run",settle.enabled?0:2000000000LL,XrTime(testSeconds)*1000000000LL,interval);
            if(fight)familyWindow.print("contact",entry?4300000000LL:29300000000LL,
                entry?11400000000LL:36400000000LL,interval);
        }
        if(pace)CloseHandle(pace);
        CloseHandle(event);
        if(settle.enabled&&(!settle.started||settle.regressed)){std::fflush(stdout);return 3;}
        if(still||impact){
            writeStills();
            return stopped&&created==destroyed&&acquired==released&&captured==stillCount&&
                   minX==maxX&&minYaw==maxYaw?0:3;
        }
        std::printf("Live bridge: projections=%d unique=%d travel=%.1f mm buffers=%d/%d\n",projections,
            familyQA?int(realCount):distinct,(maxX-minX)*1000,acquired,released);
        std::sort(ages.begin(),ages.end());
        if(!ages.empty())std::printf("Matched=%zu age_ms p10=%.1f p50=%.1f p95=%.1f\n",
            ages.size(),ages[ages.size()/10]/1000.,ages[ages.size()/2]/1000.,ages[ages.size()*95/100]/1000.);
        std::printf("Yaw range=%.1f degrees\n",(maxYaw-minYaw)*57.29578);
        std::fflush(stdout);
        if(displaySoak){
            if(actualPairs.size()<2)return 3;
            double gap=0;
            for(size_t k=1;k<actualPairs.size();++k)gap=std::max(gap,actualPairs[k]-actualPairs[k-1]);
            std::printf("QA display soak first=%.3f last=%.3f longest=%.3f seconds\n",actualPairs.front(),actualPairs.back(),gap);
            if(actualPairs.front()>6||actualPairs.back()<testSeconds-1||gap>1.0)return 3;
        }
        if(stillHead||_wgetenv(L"RCVR_QA_TWIN")||_wgetenv(L"RCVR_QA_BRAWL"))return stopped&&acquired==released&&created==destroyed&&
            (familyQA?realCount>50:distinct>50)&&minX==maxX&&minYaw==maxYaw?0:3;
        if(fixture==menu)return acquired==released&&created==destroyed&&released>30&&projections==0?0:3;
        // Pausing ends the head sweep early. Verify the stereo -> quad
        // transition and a stable menu instead of measuring a full yaw arc.
        if(fixture==pause)return stopped&&acquired==released&&created==destroyed&&
            int(ages.size())==distinct&&distinct>30&&pauseQuads>60&&(!resume||resumeFrames>=30)?0:3;
        return stopped&&created==destroyed&&int(ages.size())==distinct&&distinct>30&&maxX-minX>.06f&&maxYaw-minYaw>.64f?0:3;
    }
    void run(){
        const std::wstring name=L"Local\\RCVR-test-"+std::to_wstring(GetCurrentProcessId());
        event=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
        EXPECT(event);
        Stop stop(name);
        session(x,stop,theater?L"D:\\Fixture\\Game\\Binaries\\Win64\\RoboCop-Win64-Shipping.exe":L"");
        EXPECT(stopped&&count==(theater?1:27)&&created==(theater?1:2)&&destroyed==created);
        EXPECT(acquired==(theater?1:54)&&acquired==released);
        CloseHandle(event);
    }
    void unwind(){
        Swap trial;
        trial.make(x,48,48,false);
        try{
            Period period(x);
            trial.draw([](Surface&,ID3D11Texture2D*){throw std::runtime_error("test failure");});
            EXPECT(false);
        }catch(const std::runtime_error& ex){EXPECT(std::string(ex.what())=="test failure");}
        EXPECT(acquired==1&&acquired==released&&!phase);
    }
    void stereoFeed(){
        // Simulate the incoming Unreal viewport with a different solid
        // colour per eye. Use the actual queued marker readback and OpenXR
        // projection submission. Neither the engine nor a desktop is read.
        constexpr UINT w=1121,h=546;
        StereoFeed feed;
        feed.output.active=true;
        EXPECT(!direct::allQueuesIdle(24,23,25,25));
        EXPECT(!direct::allQueuesIdle(24,24,25,24));
        EXPECT(!direct::allQueuesIdle(24,UINT64_MAX,25,25));
        EXPECT(!direct::allQueuesIdle(24,24,25,UINT64_MAX));
        EXPECT(direct::allQueuesIdle(24,24,25,25));
        EXPECT(direct::allQueuesIdle(24,24,0,0));
        EXPECT(rcvr::direct::transientMiss(24,43));
        EXPECT(rcvr::direct::transientMiss(8,76));
        EXPECT(!rcvr::direct::transientMiss(9,65));
        EXPECT(!rcvr::direct::transientMiss(4,110));
        EXPECT(!Direct::finishReads(nullptr,nullptr));
        EXPECT(Direct::finishReads(x.gfx.device.p,x.gfx.context.p));
        std::puts("PASS WARP exit drain: D3D11 read completion and null guard");
        EXPECT(!feed.streamExpired(1000000000,false));
        EXPECT(!feed.streamExpired(1649999999,false));
        EXPECT(feed.streamExpired(1650000000,false));
        EXPECT(!feed.streamExpired(1650000001,true));
        EXPECT(!feed.streamExpired(2600000000,false));
        feed.output.active=false;
        EXPECT(!feed.streamExpired(3600000000,false));
        feed.gpu.started=Clock::now();
        EXPECT(feed.gpu.startupExpired(feed.gpu.started+std::chrono::seconds(11)));
        feed.gpu.connectedOnce=true;feed.gpu.reset();
        EXPECT(!feed.gpu.startupExpired(feed.gpu.started+std::chrono::hours(1)));
        feed.gpu.eyeRequest=direct::requestEyes;
        feed.output.active=true;
        EXPECT(!feed.needsRestart(1000000000,false));
        EXPECT(!feed.needsRestart(3499999999LL,false));
        EXPECT(feed.needsRestart(3500000000LL,false));
        EXPECT(!feed.needsRestart(3600000000LL,true));
        EXPECT(!feed.needsRestart(6500000000LL,false));
        feed.output.active=false;
        EXPECT(!feed.needsRestart(9500000000LL,false));
        feed.gpu.eyeRequest=0;feed.gpu.connectedOnce=false;
        Theater screen;
        GpuTimer gpu;
        Anchor anchor;anchor.valid=true;
        XrTime sampleTime=87150000000LL;
        RigInput raw;raw.head={{},true};raw.predictedNs=sampleTime;
        XrView eyes[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        for(int i=0;i<2;++i){
            eyes[i].pose=identity();
            eyes[i].pose.position.x=i?.032f:-.032f;
            eyes[i].fov={-.78f,.81f,.82f,-.79f};
            raw.eyes[i]={sample(eyes[i].pose),{-.78,.81,.82,-.79},sampleTime};
        }
        RigOrigin origin;
        auto rig=buildRig(raw,origin,960,960,{},1.06);
        EXPECT(rig.valid);
        auto packed=rig;
        wire::Packet data;
        data.gestures=0xb3;data.flags=33;
        feed.packing.apply(packed,data);
        EXPECT((data.flags&255)==97&&(data.gestures&255)==0xb3);
        for(int i=0;i<2;++i){
            auto u=packed.uv[i];
            EXPECT(u.v0>=.025&&u.v1<=1&&u.u0>=0&&u.u1<=1);
            EXPECT(u.u1-u.u0>rig.uv[i].u1-rig.uv[i].u0);
            auto bits=i?data.gestures:data.flags;
            double l=((bits>>8)&63)/256.,r=((bits>>20)&63)/256.;
            EXPECT(std::abs(l+u.u0*(1-l-r)-rig.uv[i].u0)<1e-6);
        }
        XrRect2Di cuts[2]={{{16,140},{490,580}},{{525,160},{499,610}}};
        const auto vp=StereoFeed::region(cuts,1024,800);
        EXPECT(vp.TopLeftX==12&&vp.TopLeftY==136&&vp.Width==1012&&vp.Height==638);
        auto framed=ImageQueue::client(2562,1479,2560,1440);
        EXPECT(VrWindow::surface(1280).cx==0);
        EXPECT(VrWindow::surface(2048).cx==4224&&VrWindow::surface(2048).cy==2376);
        EXPECT(VrWindow::surface(2560).cx==5120);
        EXPECT(VrWindow::fit(2560,4096,4096).cx==4096&&VrWindow::fit(2560,4096,4096).cy==2304);
        EXPECT(VrWindow::fit(2048,8192,2049).cy==2034);
        EXPECT(VrWindow::fit(2048,4095,4096).cx==4064);
        EXPECT(VrWindow::fit(2560,0,0).cx==0);
        {
            XR test;
            EXPECT(VrWindow::choose(0,test).w==1536);
            test.eyes[0].recommendedImageRectWidth=2064;
            test.eyes[1].recommendedImageRectWidth=2016;
            for(auto& eye:test.eyes)eye.recommendedImageRectHeight=2208;
            auto conf=VrWindow::choose(0,test);
            EXPECT(conf.w!=conf.h&&conf.w%16==0&&conf.h%16==0);
            EXPECT(conf.w*conf.h<=1920*1920&&conf.w*conf.h>1850*1850);
            EXPECT(conf.window.cx*9==conf.window.cy*16);
            EXPECT(conf.window.cx*.49>=conf.w&&conf.window.cy*.956>=conf.h);
            EXPECT(VrWindow::choose(2048,test).w==2048);
            for(auto& eye:test.eyes){
                eye.recommendedImageRectWidth=2112;eye.recommendedImageRectHeight=2304;
            }
            auto full=VrWindow::choose(100,test);
            EXPECT(full.w==2112&&full.h==2304);
            EXPECT(full.window.cx==4320&&full.window.cy==2430);
            auto detail=VrWindow::choose(125,test);
            EXPECT(detail.w==2640&&detail.h==2880&&detail.window.cx==0);
            for(auto& eye:test.eyes){
                eye.recommendedImageRectWidth=2992;eye.recommendedImageRectHeight=3264;
            }
            detail=VrWindow::choose(125,test);
            EXPECT(detail.w==2800&&detail.h==3056&&detail.w*detail.h<8700000);
            for(auto& eye:test.eyes){
                eye.recommendedImageRectWidth=2112;eye.recommendedImageRectHeight=2304;
            }
            for(auto& eye:test.eyes)eye.maxImageRectWidth=1960;
            auto bounded=VrWindow::choose(100,test);
            EXPECT(bounded.w==1904&&bounded.h==2080&&bounded.window.cx<=1960*2);
            for(auto& eye:test.eyes)eye.maxImageRectWidth=0;
            for(auto& eye:test.eyes){
                eye.recommendedImageRectWidth=1600;
                eye.recommendedImageRectHeight=1728;
            }
            auto low=VrWindow::choose(0,test);
            EXPECT(low.w==1600&&low.h==1728);
            test.surfaceLimitW=3072;
            EXPECT(VrWindow::choose(0,test).window.cx<=3072);
            test.eyes[1].maxImageRectWidth=1280;
            EXPECT(VrWindow::choose(0,test).window.cx<=2560);
        }
        EXPECT(framed.left==1&&framed.top==38&&framed.right==2561&&framed.bottom==1478);
        auto flat=ImageQueue::client(2560,1440,2560,1440);
        EXPECT(flat.left==0&&flat.top==0&&flat.right==2560&&flat.bottom==1440);
        auto stale=ImageQueue::client(1920,1080,2560,1440);
        EXPECT(stale.top==0&&stale.right==1920&&stale.bottom==1080);
        feed.history.save(511,rig,eyes);
        tests::Pixels pixels(w*h);
        for(UINT y=0;y<h;++y)for(UINT px=0;px<w;++px)pixels[y*w+px]=px<w/2?0xff00ff00:0xff0000ff;
        const int area=int(w/4)+25,row=300;
        for(int dy=-4;dy<=4;++dy)for(int dx=-4;dx<=4;++dx)
            pixels[(row+dy)*w+area+dx]=((dx+dy)&1)?0xff7a7a7a:0xff868686;
        pixels[row*w+area+3]=0xff00ff00;
        const auto mark=[&](unsigned word){
            for(int j=0;j<24;++j){
                auto center=marker::row(h)*w+marker::col(w,j);
                std::fill_n(&pixels[center-1],3,(word&(1u<<(23-j)))?0xffffffff:0xff000000);
            }
        };
        for(unsigned k=0;k<256;++k){
            mark(0xd60000|(k<<8)|(255-k));
            EXPECT(marker::read(pixels.data()+w*marker::row(h),w)==int(k)+marker::rawTag);
            mark(0xd60000|(k<<8)|((255-k)^2));
            EXPECT(marker::read(pixels.data()+w*marker::row(h),w)==marker::bad);
            mark(0xb20000|(k<<8)|(255-k));
            EXPECT(marker::read(pixels.data()+w*marker::row(h),w)==int(k));
            mark(0xb20000|(k<<8)|((255-k)^2));
            EXPECT(marker::read(pixels.data()+w*marker::row(h),w)==marker::bad);
        }
        mark(0xb2ff00);
        auto tex=tests::texture(x.gfx,w,h,DXGI_FORMAT_B8G8R8A8_UNORM,&pixels);
        feed.images.push(x.gfx,tex.p);
        x.gfx.context->Flush();
        int code=-1;
        ID3D11Texture2D* newest=nullptr;
        for(int i=0;i<200&&!newest;++i){
            newest=feed.images.newest(x.gfx,code);if(!newest)Sleep(1);
        }
        EXPECT(newest&&code==255);
        auto time=sampleTime+20000000;
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code+marker::rawTag));
        feed.gpu.eyeRequest=direct::requestEyes;
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code+marker::rawTag));
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code));
        feed.gpu.eyePair=true;
        EXPECT(!feed.consume(x,screen,gpu,time,newest,marker::missing));
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code));
        feed.gpu.eyePair=false;feed.gpu.eyeRequest=0;
        EXPECT(!feed.consume(x,screen,gpu,sampleTime-1,newest,code));
        EXPECT(!feed.consume(x,screen,gpu,sampleTime+200000000,newest,code));
        EXPECT(!feed.consume(x,screen,gpu,time,newest,1));
        EXPECT(feed.consume(x,screen,gpu,time,newest,code));
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code));
        EXPECT(feed.layer(x,screen,anchor,time)->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        auto& a=feed.views[0];auto& b=feed.views[1];
        EXPECT(a.pose.position.x<0&&b.pose.position.x>0);
        EXPECT(a.subImage.swapchain==b.subImage.swapchain);
        EXPECT(a.subImage.imageRect.offset.x+a.subImage.imageRect.extent.width<=b.subImage.imageRect.offset.x);
        auto* swap=reinterpret_cast<FakeSwap*>(a.subImage.swapchain);
        auto result=tests::read(x.gfx,swap->buffers[0].p);
        EXPECT(result[w*300+w/4]==0xff00ff00&&result[w*300+3*w/4]==0xff0000ff);
        // Flat +/-6 code noise should fall to +/-2 without bleeding
        // brightness or colour from a single-pixel green reticle.
        for(int dx=-1;dx<=1;++dx)EXPECT(std::abs(int(result[row*w+area+dx]&255)-128)<=2);
        EXPECT(result[row*w+area+3]==0xff00ff00);
        EXPECT(!feed.layer(x,screen,anchor,sampleTime+200000000));
        // A 155 ms pipeline followed by a normal 33 ms game tick must
        // not flicker or re-arm controls. A real stall disables input
        // sooner than presentation. A new late marker is still rejected.
        ViewHistory slow;
        slow.submitted=sampleTime-35000000;
        slow.save(511,rig,eyes);
        EXPECT(!slow.get(code,sampleTime+200000000));
        EXPECT(slow.get(code,sampleTime+200000000,true));
        EXPECT(!slow.get(code,sampleTime+216000000,true));
        slow.submitted=sampleTime-81000000;
        EXPECT(!slow.get(code,sampleTime+200000000,true));
        slow.submitted=sampleTime;
        EXPECT(!slow.get(code,sampleTime+120000000,true));
        feed.lastDelivery=sampleTime+155000000;
        EXPECT(feed.layer(x,screen,anchor,sampleTime+188000000));
        EXPECT(feed.recent(sampleTime+188000000,100000000));
        EXPECT(!feed.recent(sampleTime+265000000,100000000));
        EXPECT(feed.layer(x,screen,anchor,sampleTime+265000000));
        EXPECT(!feed.layer(x,screen,anchor,sampleTime+331000000));
        feed.resizeInProgress=true;
        EXPECT(feed.layer(x,screen,anchor,sampleTime+331000000));
        EXPECT(!feed.layer(x,screen,anchor,sampleTime+480000000));
        for(int i=0;i<8;++i)EXPECT(!feed.consume(x,screen,gpu,time,newest,marker::missing));
        EXPECT(feed.paired&&feed.monoCount==0);
        feed.resizeInProgress=false;
        for(int i=0;i<3;++i)EXPECT(feed.consume(x,screen,gpu,time,newest,marker::missing)==(i==2));
        EXPECT(feed.layer(x,screen,anchor,time)->type==XR_TYPE_COMPOSITION_LAYER_QUAD);
        feed.reset();
        EXPECT(!feed.history.get(code,time));
        EXPECT(created==1&&released==2);
        feed.gpu.eyeRequest=direct::requestEyes;
        feed.gpu.eyePair=true;
        feed.history.save(511,rig,eyes);
        EXPECT(feed.consume(x,screen,gpu,time,newest,code+marker::rawTag));
        EXPECT(!feed.consume(x,screen,gpu,time,newest,code+marker::rawTag));
        EXPECT(feed.rawPairs==1&&feed.otherPairs==1&&feed.windowPolls==0);
        EXPECT(feed.layer(x,screen,anchor,time)->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        EXPECT(created==1&&released==3);
        // Classic Direct: a cut releases the two eye render targets. Do
        // not treat old unmarked composites as a movie or wait three extra
        // frames after the producer confirms a desktop generation.
        feed.filmRequested=true;
        EXPECT(feed.layer(x,screen,anchor,sampleTime+220000000)->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        for(int i=0;i<5;++i)EXPECT(!feed.consume(x,screen,gpu,time,newest,marker::missing));
        EXPECT(feed.paired&&feed.monoCount==0);
        feed.gpu.eyePair=false;
        EXPECT(feed.consume(x,screen,gpu,time,newest,marker::missing));
        EXPECT(feed.layer(x,screen,anchor,time)->type==XR_TYPE_COMPOSITION_LAYER_QUAD);
        EXPECT(!feed.paired&&feed.gpu.raw()&&screen.quad.eyeVisibility==XR_EYE_VISIBILITY_BOTH);
        EXPECT(screen.quad.subImage.imageRect.extent.width==int(w));
        feed.filmRequested=false;
        feed.gpu.eyePair=true;
        rig.predictedNs=time;
        feed.history.save(512,rig,eyes);
        EXPECT(feed.consume(x,screen,gpu,time,newest,marker::rawTag));
        EXPECT(feed.layer(x,screen,anchor,time)->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        EXPECT(feed.rawPairs==2&&created==1&&released==5);
    }
};
}
int wmain(int argc,wchar_t** argv){
    static_assert(familyGraphicsMask(true,false,true,16303ull<<20)==rcvr::wire::familyGraphics);
    static_assert(familyGraphicsMask(true,true,true,16303ull<<20)==rcvr::wire::familyTextures);
    static_assert(familyGraphicsMask(true,false,true,12288ull<<20)==rcvr::wire::familyTaa);
    static_assert(familyGraphicsMask(false,false,true,0)==0);
    static_assert(familyGraphicsMask(false,false,false,24576ull<<20)==0);
    {
        using Game=host::FamilyOptics::Model;
        const auto start=host::Clock::now();
        auto preserve=[&](int ms,bool play=true,bool active=true,bool own=true,Game model=Game::unfinishedBusiness){
            return host::keepFamilySurface(own,true,active,play,model,start,start+std::chrono::milliseconds(ms));
        };
        EXPECT(!preserve(-1)&&preserve(2099,false)&&!preserve(2100,false));
        EXPECT(preserve(560)&&preserve(2599)&&!preserve(2600)&&preserve(420,true,true,true,Game::rogueCity));
        EXPECT(preserve(1277,true,true,true,Game::rogueCity)&&preserve(2011,false,true,true,Game::rogueCity));
        EXPECT(!preserve(10,true,false)&&!preserve(10,true,true,false));
        host::FamilyPanel layout;
        const XrTime sample=4000000000;
        // The game can keep emitting ordinary unlabeled frames at 120 Hz
        // while a camera is being restored or a menu signal is in flight.
        EXPECT(layout.allow(sample,false,false,false,false));
        EXPECT(!layout.uncertain(false,false));
        for(int i=0;i<14;++i)
            EXPECT(!layout.allow(sample+i*8333333LL,true,false,true,true));
        EXPECT(layout.allow(sample+14*8333333LL,true,false,true,true));
        EXPECT(layout.uncertain(false,true));
        layout.flat(true,sample+14*8333333LL);
        const auto commit=layout.delivered;
        EXPECT(layout.live(commit)&&!layout.live(commit-1));
        EXPECT(layout.live(commit+420000000)&&!layout.live(commit+420000001));
        EXPECT(!layout.allow(commit+430000000,false,false,true,false));
        EXPECT(!layout.live(commit+430000000));
        layout.fullCanvas=true;
        EXPECT(!layout.uncertain(false,true)&&layout.allow(commit+440000000,true,false,true,true));
        // Changing the UI signal cannot widen an already committed right-eye shot.
        EXPECT(layout.packed);
        layout.flat(false,commit+440000000);
        EXPECT(!layout.packed&&layout.live(commit+1000000000));
        layout.fullCanvas=false;
        EXPECT(layout.allow(commit+1100000000,true,true,true,true)&&!layout.uncertain(true,true));
        host::StereoMotion motion;
        motion.enabled=true;motion.frames=2;motion.projected=true;
        motion.surfaceHistory(false);
        EXPECT(motion.spatialOnly&&!motion.projected&&motion.frames==0);
        motion.surfaceHistory(true);
        EXPECT(!motion.spatialOnly&&!motion.failed);
        host::FamilyRateGate gate;
        constexpr auto game=host::FamilyOptics::Model::rogueCity;
        for(int i=0;i<6;++i) EXPECT(!gate.update(game,13888889));
        gate.requested=true;
        for(int i=0;i<6;++i) EXPECT(!gate.update(host::FamilyOptics::Model::unfinishedBusiness,13888889));
        for(auto other : {11111111,12500000,16666667,0}) {
            for(int i=0;i<5;++i) EXPECT(gate.update(game,13888888+i%2)==(i>=3));
            EXPECT(!gate.update(game,other));
        }
    }
    testFamilyCounter();
    testFamilyHold();
    testFamilySelection();
    if(argc==2&&!wcscmp(argv[1],L"--test-family-counts")){
        std::puts("PASS Family: source timestamps, stationary pose, prediction, restore, repeats, full-window gaps");
        return 0;
    }
    {
        host::PairPacing p;
        p.push(13888889,0);p.push(-100,13888889);
        for(int i=0;i<18;++i)p.push(13888889,13888889);
        p.push(27777778,13888889);p.push(41666667,13888889);
        if(p.gaps.count!=20||p.longGaps!=2||std::abs(p.gaps.p95()-27.777778)>.0001||
            std::abs(p.worst-41.666667)>.0001)return 9;
        p.clear();
        if(p.gaps.count||p.longGaps||p.worst)return 9;
    }
    if(argc>1){
        if(argc!=4||!gameFile(argv[2],argv[3]))return 2;
        const std::wstring mode=argv[1];
        if(mode!=L"--spike"&&mode!=L"--menu"&&mode!=L"--pause"&&mode!=L"--resume"&&mode!=L"--feet"&&mode!=L"--heal"&&mode!=L"--sprint"&&mode!=L"--wheel"&&mode!=L"--fast"&&mode!=L"--high"&&mode!=L"--ultra"&&mode!=L"--super"&&
           mode!=L"--salvo16"&&mode!=L"--loot16"&&mode!=L"--peek16"&&mode!=L"--range16"&&mode!=L"--stairs16"&&mode!=L"--kit16"&&mode!=L"--kit17"&&mode!=L"--use"&&mode!=L"--scan"&&mode!=L"--scan-pan"&&mode.rfind(L"--walk:",0)!=0&&
           mode!=L"--game-loop"&&mode!=L"--baseline"&&mode!=L"--window"&&mode!=L"--direct-full"&&
           mode!=L"--cinema"&&mode!=L"--pace90"&&mode!=L"--pace72"&&mode!=L"--hold16"&&mode!=L"--hold17"&&
           mode!=L"--xr16"&&mode!=L"--xr17"&&mode!=L"--supersoak17"&&mode!=L"--soak16"&&mode!=L"--soak17"&&mode!=L"--rack16"&&mode!=L"--rack17"&&mode!=L"--grip16"&&mode!=L"--grip17"&&mode!=L"--exercise16"&&mode!=L"--exercise17"&&mode!=L"--manual16"&&mode!=L"--manual17")return 2;
        try{SetProcessDPIAware();return Fake(false,true).liveTest(argv[3],mode);}
        catch(const std::exception& e){std::printf("ERROR %s\n",e.what());return 1;}
    }
    testWristMenu();
    Fake(false).run();
    Fake(true).run();
    Fake(false).unwind();
    Fake(false).testSticks();
    std::puts("PASS OpenXR mock: stick polling, quantization, inactive hand, lost tracking, lost focus, desktop");
    Fake(false).stereoFeed();
    std::puts("PASS game bridge mock: 256 markers, RGB per eye, subrects, stale, future, corrupt, duplicate and menu");
    std::puts("PASS OpenXR mock + WARP: 27 stereo submissions, theater title, invalid tracking, hidden frames, stop, unwind");
    return 0;
}
