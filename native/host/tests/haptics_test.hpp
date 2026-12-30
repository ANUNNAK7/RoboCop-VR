#pragma once
#include "../haptics.hpp"

namespace host::tests {
// No driver, headset or graphics initialization. Real pipe with the same
// lifetime as Lua's open/write/close, plus a two-channel XR output spy.
inline void hapticsTest(){
    XR x;
    Haptics feedback;
    ViewHistory history;
    const uint32_t token=GetCurrentProcessId()^0xa973b562u;
    feedback.open(token);
    if(feedback.pipe==INVALID_HANDLE_VALUE)fail("haptic pipe");
    static int played[2],stopped[2];
    static float amplitude[2];
    played[0]=played[1]=stopped[0]=stopped[1]=0;
    x.hands[0]=17;x.hands[1]=18;
    x.vibration=reinterpret_cast<XrAction>(uintptr_t(42));
    x.running=x.focused=true;
    x.xrApplyHapticFeedback=[](XrSession,const XrHapticActionInfo* info,const XrHapticBaseHeader* header){
        const auto& p=*reinterpret_cast<const XrHapticVibration*>(header);
        const auto i=info->subactionPath-17;
        if(i>1||info->type!=XR_TYPE_HAPTIC_ACTION_INFO||!info->action||p.type!=XR_TYPE_HAPTIC_VIBRATION||
           p.amplitude<=0||p.amplitude>1||p.duration<=0||p.duration>40000000)fail("invalid haptic");
        ++played[i];amplitude[i]=p.amplitude;
        return XR_SUCCESS;
    };
    x.xrStopHapticFeedback=[](XrSession,const XrHapticActionInfo* info){
        const auto i=info->subactionPath-17;
        if(i>1)fail("invalid haptic stop");
        ++stopped[i];return XR_SUCCESS;
    };
    const auto path=Haptics::name(token);
    auto post=[&](Haptics::Message message){
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                nullptr,OPEN_EXISTING,0,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        DWORD written=0;
        const bool ok=WriteFile(file,&message,sizeof(message),&written,nullptr)&&written==sizeof(message);
        CloseHandle(file);
        return ok;
    };
    constexpr XrTime first=1000000000;
    Haptics::Message p{{'R','C','H','1'},token,first,19,{9,14}};
    auto advance=[&](int ms){
        p.predicted=first+ms*1000000LL;++p.seq;
        auto& row=history.entries[p.seq&255];
        row.seq=p.seq;row.predicted=p.predicted;
    };
    auto tick=[&](int ms,unsigned mask){
        feedback.tick(x,history,first+ms*1000000LL,mask);
    };
    tick(0,3);
    advance(10);
    if(!post(p)||post(p))fail("haptic backpressure");
    tick(20,3);
    if(played[0]!=1||played[1]!=1||amplitude[0]>=amplitude[1])fail("haptic routing");
    if(!post(p))fail("haptic reconnect");
    tick(22,2);
    if(played[0]!=1||played[1]!=1||stopped[0]!=1||stopped[1])fail("haptic duplicate or lost left");
    advance(23);
    if(!post(p))fail("haptic post");
    tick(24,0);
    if(stopped[1]!=1)fail("haptic pause");
    tick(26,3);
    advance(25);
    if(!post(p))fail("haptic stale post");
    tick(55,3);
    advance(56);++p.token;
    if(!post(p))fail("haptic stale token");
    tick(65,3);p.token=token;
    advance(66);++p.seq;
    if(!post(p))fail("haptic stale seq");
    tick(75,3);
    advance(76);tick(150,3);
    if(!post(p))fail("haptic expiry");
    tick(178,3);
    if(played[0]!=1||played[1]!=1)fail("stale haptics");
    advance(180);p.code[0]=15;p.code[1]=999;
    if(!post(p))fail("haptic restart");
    tick(190,3);x.focused=false;tick(200,3);
    if(played[0]!=2||played[1]!=1||stopped[0]!=2)fail("haptic focus or invalid code");
    report("PASS haptic pipe, both hands, stale messages, pause and focus");
}
}
