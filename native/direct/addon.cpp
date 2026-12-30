// ReShade 6.9.1 add-on. The present event runs before ReShade effects and
// provides the graphics queue used by DXGI. No system-wide capture.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "producer.hpp"
#include <reshade.hpp>
#include <cstdio>
#include "eye_targets.hpp"
namespace eyes=rcvr::direct::eyes;

namespace {
using namespace reshade;
rcvr::direct::Producer* sender=nullptr;
api::swapchain* current=nullptr;
SRWLOCK gate=SRWLOCK_INIT;
HRESULT last=S_FALSE;
LONG64 lastSession=0;
unsigned miss=0;
bool livePair=false;
bool checkedInput=false,shaderInput=false,reportedInput=false;

#ifndef RCVR_EYE_DIAGNOSTIC
ULONGLONG missStart=0;
bool reportedCopy=false;
void repeatMonitor(ID3D12CommandQueue* queue,ID3D12Resource* buffer){
    if(sender->repeatDesktop(queue,buffer)&&!reportedCopy){
        reportedCopy=true;
        log::message(log::level::info,"RCVR monitor: reused completed desktop frame between eye updates");
    }
}
#endif

void report(HRESULT hr){
    if(hr==last||hr==S_FALSE)return;
    last=hr;
    if(hr==S_OK)log::message(log::level::info,"RCVR D3D12 stereo transport active");
    else {
        char text[96];
        std::snprintf(text,sizeof(text),"RCVR D3D12 transport unavailable (0x%08lx)",(unsigned long)hr);
        log::message(log::level::warning,text);
    }
}

HRESULT submit(api::command_queue* queue,api::swapchain* chain){
    if(!sender||!queue||!chain||(current&&chain!=current)||
       queue->get_device()->get_api()!=api::device_api::d3d12)return S_FALSE;
    auto window=static_cast<HWND>(chain->get_hwnd());
    if(!window||!sender->wants(window)){
        if(eyes::detail::device.load())eyes::cancel();
        lastSession=0;livePair=false;miss=0;
        return S_FALSE;
    }
#ifdef RCVR_EYE_DIAGNOSTIC
    // A diagnostic build has no access to the contents of either eye or
    // the backbuffer. Only the normal WGC host can submit display frames.
    LONG64 id=0;
    const auto request=sender->eyeProbe(id);
    if(request){
        current=chain;
        const auto snap=eyes::present(queue->get_device(),UINT(request&65535),UINT((request>>16)&65535),id,queue);
        sender->eyeStatus(snap.count[0]+32*snap.count[1]+1024*snap.ordered+2048*snap.verified);
    }else if(eyes::detail::device.load())eyes::cancel();
    return S_FALSE;
#else
    // Both SDR and HDR10 can be R10G10B10A2. Only sample an explicitly
    // confirmed SDR signal. Retire the shared ring on a live switch to HDR.
    if(chain->get_color_space()!=api::color_space::srgb){
        sender->suspend();
        return DXGI_ERROR_UNSUPPORTED;
    }
    auto* graphics=reinterpret_cast<ID3D12CommandQueue*>(queue->get_native());
    auto* swapchain=reinterpret_cast<IDXGISwapChain*>(chain->get_native());
    if(!graphics||!swapchain)return E_POINTER;
    Microsoft::WRL::ComPtr<ID3D12Resource> frame;
    HRESULT hr=swapchain->GetBuffer(chain->get_current_back_buffer_index(),
        IID_PPV_ARGS(frame.GetAddressOf()));
    if(FAILED(hr))return hr;
    current=chain;
    LONG64 id=0;
    const auto request=sender->eyeProbe(id);
    if(request&rcvr::direct::endEyes){
        // No waits, allocations or new submits on a retiring session.
        // Ack only after BOTH queues, even if the desktop is already idle.
        if(sender->endEyesReady()){
            if(eyes::detail::device.load())eyes::cancel();
            if(livePair)log::message(log::level::info,"RCVR eyes: stop both queues complete");
            livePair=false;miss=0;
            sender->eyeStatus(rcvr::direct::idleEyes);
        }
        return S_FALSE;
    }
    if(request&rcvr::direct::requestEyes){
        if(lastSession!=id){livePair=false;reportedCopy=false;reportedInput=false;miss=0;lastSession=id;}
        const UINT w=UINT(request&65535),h=UINT((request>>16)&65535);
        const auto snap=eyes::present(queue->get_device(),w,h,id,queue,(request&rcvr::direct::inspectTargets)!=0);
        const LONG64 state=snap.count[0]+32*snap.count[1]+1024*snap.ordered+2048*snap.verified;
        if(snap.allowSample&&snap.held[0]&&snap.held[1]){
            // Retain the scene writer through GPU submission. The ring
            // fences it in both directions if DXGI uses another queue.
            if(!checkedInput){
                // GetDesc is valid for both flip-model and legacy swap chains.
                // DXGI_USAGE_SHADER_INPUT is a strict prerequisite, even if
                // the resource descriptor alone would allow an SRV.
                DXGI_SWAP_CHAIN_DESC info{};
                shaderInput=SUCCEEDED(swapchain->GetDesc(&info))&&(info.BufferUsage&DXGI_USAGE_SHADER_INPUT);
                checkedInput=true;
            }
            hr=sender->presentEyes(graphics,frame.Get(),snap.held[0].Get(),snap.held[1].Get(),w,h,snap.writer.Get(),shaderInput);
            if(!reportedInput&&hr==S_OK){
                reportedInput=true;
                log::message(log::level::info,sender->samplesBack()?
                    "RCVR HUD: DXGI input, copies=0 + spectator":"RCVR HUD: cached input, copies=1 + spectator");
            }
            if(!livePair&&hr==S_OK)log::message(log::level::info,
                snap.writer&&snap.writer.Get()!=graphics?"RCVR eyes: dual queue GPU fences":"RCVR eyes: same queue");
            if(hr==S_OK)livePair=true;
            else if(hr==S_FALSE&&livePair)repeatMonitor(graphics,frame.Get());
            miss=0;
            const bool desktop=livePair&&(request&rcvr::direct::spectatorRequest)&&sender->hasDesktop();
            sender->eyeStatus(state|(livePair?rcvr::direct::eyesReady:0)|(desktop?rcvr::direct::spectatorReady:0));
            return hr;
        }
        // Never repeat one eye, or reallocate the ring on a single late frame.
        if(livePair){
            const auto now=GetTickCount64();
            if(!miss)missStart=now;
            if(rcvr::direct::transientMiss(++miss,now-missStart)){
                repeatMonitor(graphics,frame.Get());
                return S_FALSE;
            }
        }
        livePair=false;
        sender->eyeStatus(state);
    }else if(eyes::detail::device.load())eyes::cancel();
    return sender->present(graphics,frame.Get());
#endif
}

void onPresent(api::command_queue* queue,api::swapchain* chain,
               const api::rect*,const api::rect*,uint32_t,const api::rect*){
    if(!TryAcquireSRWLockExclusive(&gate))return;
    report(submit(queue,chain));
    ReleaseSRWLockExclusive(&gate);
}
#ifndef RCVR_EYE_DIAGNOSTIC
void onFinishPresent(api::command_queue*,api::swapchain* chain){
    if(!chain||!TryAcquireSRWLockExclusive(&gate))return;
    rcvr::direct::Producer::TagStats stats;
    const bool logStats=sender&&chain==current&&sender->finishPresent(stats);
    ReleaseSRWLockExclusive(&gate);
    if(logStats){
        char text[144];
        std::snprintf(text,sizeof(text),"RCVR family tags finish=%llu earlyRows=%llu totalRows=%llu",
            stats.checks,stats.early,stats.total);
        log::message(log::level::info,text);
    }
}
#endif
void onDestroy(api::swapchain* chain,bool resize){
    AcquireSRWLockExclusive(&gate);
    if(sender&&chain==current){
        if(resize)eyes::resized();
        else eyes::cancel();
        lastSession=0;livePair=false;miss=0;checkedInput=shaderInput=reportedInput=false;
        current=nullptr;
        last=S_FALSE;
        sender->stop();
    }
    ReleaseSRWLockExclusive(&gate);
}
}

extern "C" {
__declspec(dllexport) const char* NAME="RCVR Direct";
__declspec(dllexport) const char* DESCRIPTION="Send the active RCVR stereo pair to its local OpenXR host.";

__declspec(dllexport) bool AddonInit(HMODULE addon,HMODULE runtime){
    if(!reshade::register_addon(addon,runtime))return false;
    sender=new(std::nothrow) rcvr::direct::Producer;
    if(!sender){reshade::unregister_addon(addon,runtime);return false;}
#ifdef RCVR_EYE_DIAGNOSTIC
    eyes::start(true);
#else
    eyes::start(true,0,0,true);
    reshade::register_event<reshade::addon_event::finish_present>(onFinishPresent);
#endif
    reshade::register_event<reshade::addon_event::present>(onPresent);
    reshade::register_event<reshade::addon_event::destroy_swapchain>(onDestroy);
    return true;
}
__declspec(dllexport) void AddonUninit(HMODULE addon,HMODULE runtime){
#ifndef RCVR_EYE_DIAGNOSTIC
    reshade::unregister_event<reshade::addon_event::finish_present>(onFinishPresent);
#endif
    reshade::unregister_event<reshade::addon_event::present>(onPresent);
    reshade::unregister_event<reshade::addon_event::destroy_swapchain>(onDestroy);
    AcquireSRWLockExclusive(&gate);
    eyes::stop();
    delete sender;
    sender=nullptr;
    current=nullptr;
    ReleaseSRWLockExclusive(&gate);
    reshade::unregister_addon(addon,runtime);
}
}
