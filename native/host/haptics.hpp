#pragma once
#include "openxr.hpp"
#include "marker.hpp"

namespace host {
// A single *message* per connection, for both hands. The Lua client opens
// an available instance without waiting, writes 24 bytes and closes it.
// While a message is pending no other client can connect. A stalled XR
// thread can therefore cost one pulse, never a growing queue on game tick.
struct Haptics {
    struct Message {
        char magic[4];
        uint32_t token;
        int64_t predicted;
        uint32_t seq;
        uint16_t code[2];
    };
    static_assert(sizeof(Message)==24);
    // Code order matches equipment_vr.lua. Amplitude, duration in ms and
    // minimum interval for repeated contacts on the same hand.
    struct Pattern { float amplitude; int duration, interval; };
    static constexpr Pattern profiles[]={
        {0,0,0},      {.13f,13,105}, // wall
        {.24f,16,75}, {.19f,28,90},  // grip and holster
        {.28f,19,45}, {.26f,17,45},  // release magazine / insert shell
        {.38f,24,55}, {.32f,23,35},  // seat magazine / close pump
        {.46f,28,40}, {.27f,17,25},  // pull slide / support hand
        {.31f,35,70}, {.22f,20,70},  // extend / retract spike
        {.58f,32,55}, {.65f,32,60},  // spike contact / punch
        {.61f,26,16}, {.78f,40,22}   // shot / heavy shot
    };
    struct Motor {
        XrTime start=0,last=0,until=0;
        unsigned code=0;
    } motors[2];
    uint32_t owner=0;
    XrTime previous=0,accepted=0;
    HANDLE pipe=INVALID_HANDLE_VALUE;
    bool warned=false,confirmed=false;
    Haptics()=default;
    Haptics(const Haptics&)=delete;
    ~Haptics(){if(pipe!=INVALID_HANDLE_VALUE)CloseHandle(pipe);}
    static std::wstring name(uint32_t token){
        return L"\\\\.\\pipe\\RCVR-Haptic-"+std::to_wstring(token);
    }
    void open(uint32_t token){
        owner=token;
        pipe=CreateNamedPipeW(name(token).c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,
            1,128,4096,0,nullptr);
        if(pipe==INVALID_HANDLE_VALUE){report("HAPTICS channel unavailable");return;}
        ConnectNamedPipe(pipe,nullptr);
    }
    bool receive(Message& m){
        DWORD received=0;
        const bool ok=ReadFile(pipe,&m,sizeof(m),&received,nullptr)!=FALSE;
        if(!ok){
            const auto code=GetLastError();
            if(code==ERROR_PIPE_LISTENING||code==ERROR_NO_DATA)return false;
        }
        DisconnectNamedPipe(pipe);
        ConnectNamedPipe(pipe,nullptr);
        return ok&&received==sizeof(m)&&!std::memcmp(m.magic,"RCH1",4)&&m.token==owner;
    }
    void tick(XR& x,const ViewHistory& history,XrTime time,unsigned enabled){
        if(pipe==INVALID_HANDLE_VALUE||!x.vibration)return;
        Message m{};
        bool fresh=receive(m);
        if(fresh){
            const auto& row=history.entries[m.seq&255];
            fresh=m.predicted>accepted&&m.predicted<=time&&time-m.predicted<=90000000&&
                row.seq==m.seq&&row.predicted==m.predicted;
            if(fresh)accepted=m.predicted;
        }
        if(!x.focused||!x.running||x.closing||x.previewHands)enabled=0;
        const bool gap=time<=previous||time-previous>90000000;
        previous=time;
        for(int i=0;i<2;++i){
            auto& motor=motors[i];
            XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
            info.action=x.vibration;
            info.subactionPath=x.hands[i];
            if(gap||!(enabled&(1u<<i))){
                if(motor.until>time&&x.running)x.xrStopHapticFeedback(x.session,&info);
                motor={};
                if(!(enabled&(1u<<i)))continue;
            }
            if(!motor.start)motor.start=time;
            const unsigned id=m.code[i];
            if(!fresh||m.predicted<motor.start||!id||id>=std::size(profiles))continue;
            const auto& pattern=profiles[id];
            if((motor.code==id&&time-motor.last<pattern.interval*1000000LL)||
               (time<motor.until&&profiles[motor.code].amplitude>pattern.amplitude))continue;
            XrHapticVibration pulse{XR_TYPE_HAPTIC_VIBRATION};
            pulse.duration=pattern.duration*1000000LL;
            pulse.frequency=XR_FREQUENCY_UNSPECIFIED;
            pulse.amplitude=pattern.amplitude;
            const auto result=x.xrApplyHapticFeedback(x.session,&info,
                reinterpret_cast<const XrHapticBaseHeader*>(&pulse));
            if(result==XR_SUCCESS){
                motor.code=id;motor.last=time;motor.until=time+pulse.duration;
                if(!confirmed){report("HAPTICS OpenXR active");confirmed=true;}
            }else if(!warned){
                std::printf("HAPTICS unavailable xr=%d\n",int(result));
                warned=true;
            }
        }
    }
};
}
