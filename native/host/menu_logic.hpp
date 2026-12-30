#pragma once
#include "openxr.hpp"
#include <string_view>

namespace host::ui {
enum class Mode { none, menu, dialogue, game, cinema, movie, tabs };
struct Command { const char* name; unsigned key; };
// Deliberately fixed key mapping. The Lua channel cannot select an arbitrary
// virtual key, inject text, or supply a window handle.
inline constexpr Command commands[]={
    {"DASH",VK_SPACE},{"MELEE",VK_MBUTTON},{"SHIELD",'G'},{"INVENTORY",'L'},
    {"WAVE",'C'},{"SKILLS",'K'},{"TIME",'Z'},{"FIREMODE",'X'},{"HEAL",'H'},{"NIGHT",'V'}
};
struct Signal {
    Mode mode=Mode::none;
    const Command* action=nullptr;
    uint32_t seq=0;
    bool movie=false,embedded=false,paused=false,popup=false,firstPerson=false;
    bool tabs=false,confirmedMenu=false;
    // Generic MONO can also mean that the Lua rig is being rebuilt while
    // Unreal continues to render side-by-side. Only these signals prove a
    // full-width UI or a video over the two emulated views.
    bool fullCanvas()const{return mode==Mode::menu&&(confirmedMenu||movie||embedded||popup||tabs);}
    bool permitsSettings()const{return mode==Mode::menu&&!movie&&!popup&&!tabs;}
    // Both scripted actions and cuts accept the same hold-to-skip input.
    // Only the latter should ever be shown on a cinema screen.
    bool director()const{return !firstPerson&&(mode==Mode::cinema||mode==Mode::dialogue);}
    bool film()const{return movie||director();}
};
inline bool number(std::string_view s,uint32_t& result){
    if(s.empty()||s.size()>10)return false;
    uint64_t n=0;
    for(char c:s){
        if(c<'0'||c>'9')return false;
        n=n*10+unsigned(c-'0');
    }
    if(!n||n>UINT32_MAX)return false;
    result=uint32_t(n);
    return true;
}
inline Signal parse(std::string_view s,uint32_t token){
    if(s.empty()||s.back()!='\n')return {};
    s.remove_suffix(1);
    if(!s.empty()&&s.back()=='\r')s.remove_suffix(1);
    auto pos=s.find(' ');
    uint32_t found=0;
    if(pos==s.npos||!number(s.substr(0,pos),found)||found!=token)return {};
    s.remove_prefix(pos+1);
    if(s=="MONO")return {Mode::menu};
    if(s=="MONO MENU")return {Mode::menu,nullptr,0,false,false,false,false,false,false,true};
    if(s=="MONO VRP")return {Mode::menu,nullptr,0,false,true,true};
    if(s=="MONO VR")return {Mode::menu,nullptr,0,false,true};
    if(s=="MONO MOVIE")return {Mode::menu,nullptr,0,true};
    if(s=="MONO POPUP")return {Mode::menu,nullptr,0,false,false,false,true};
    if(s=="MONO TABS")return {Mode::menu,nullptr,0,false,false,false,false,false,true};
    if(s=="STEREO")return {Mode::game};
    if(s=="MONO DIALOG"||s=="STEREO DIALOG")return {Mode::dialogue};
    if(s=="MONO CUT"||s=="STEREO CUT")return {Mode::cinema};
    if(s=="STEREO ACTION")return {Mode::cinema,nullptr,0,false,false,false,false,true};
    if(s.substr(0,7)!="STEREO ")return {};
    s.remove_prefix(7);
    pos=s.find(' ');
    uint32_t seq=0;
    if(pos==s.npos||!number(s.substr(pos+1),seq))return {};
    for(const auto& item:commands)
        if(s.substr(0,pos)==item.name)return {Mode::game,&item,seq};
    return {};
}

// Pulse only a command from this uninterrupted stretch of focused game
// frames. Keep the corresponding predicted times, not a nominal refresh rate.
struct Pulses {
    struct FrameTime { uint32_t seq=0; XrTime time=0; };
    FrameTime frames[128]{};
    uint32_t last=0;
    const Command* next(Signal signal,uint32_t seq,XrTime time){
        frames[seq%128]={seq,time};
        if(!signal.action||signal.mode!=Mode::game||signal.seq<=last||signal.seq>seq)return nullptr;
        last=signal.seq;
        const auto& issued=frames[last%128];
        if(issued.seq!=last||time<issued.time||time-issued.time>300000000)return nullptr;
        return signal.action;
    }
};

inline constexpr unsigned accept=1,back=2,pause=16;
inline constexpr float neutral=.32f,press=.62f;
inline unsigned direction(XrVector2f v,unsigned prior){
    const float x=std::abs(v.x),y=std::abs(v.y);
    if(!std::isfinite(x)||!std::isfinite(y)||std::max(x,y)>1.05f)return 0;
    const auto horizontal=unsigned(v.x>0?VK_RIGHT:VK_LEFT);
    const auto vertical=unsigned(v.y>0?VK_UP:VK_DOWN);
    // Favour the current quadrant near a diagonal. Do not bounce sideways
    // while holding up, or start a new direction until it crosses the gate.
    if(prior==horizontal&&x>neutral&&x+.15f>=y)return prior;
    if(prior==vertical&&y>neutral&&y+.15f>=x)return prior;
    if(std::max(x,y)<press)return 0;
    return x>y?horizontal:vertical;
}

// A grip carried into the inventory must not flip a page. Keep a press
// across a few XR updates, since Lua observes a subset on the game thread.
// The serial (first published pose) prevents a second invocation there.
struct Pages {
    bool triggerReady=false,gripReady=false;
    uint32_t serial=0;
    int step=0;
    XrTime start=0;
    static bool pressed(bool& ready,float value){
        if(!std::isfinite(value)||value<0||value>1.01f){ready=false;return false;}
        if(value<=.24f)ready=true;
        if(value<.66f||!ready)return false;
        ready=false;
        return true;
    }
    void update(XR::Input& in,XrTime time,uint32_t seq){
        in.tabs=true;in.tabDirection=0;in.tabSeq=0;
        if(!(in.armsActive||in.rightOnly)||in.recenter||in.menu||(in.uiFace&15)){
            *this={};return;
        }
        bool forward=pressed(triggerReady,in.trigger[1]);
        bool reverse=pressed(gripReady,in.squeeze[1]);
        if(forward||reverse){
            step=int(forward)-int(reverse);
            serial=seq;start=time;
        }
        if(step&&time>=start&&time-start<180000000&&serial&&seq>=serial&&seq-serial<=32){
            in.tabDirection=step;in.tabSeq=serial;
        }else step=0;
    }
};

// Keep page presses local even when B closes Intranet while a trigger
// is held. A grip already holding a gun at entry never became a page
// press, so it remains usable when gameplay resumes.
struct PageCarry {
    bool trigger=false,grip=false;
    static void filter(bool& used,float& value,bool page){
        if(value>=0&&value<=.24f)used=false;
        else if(page)used=true;
        if(used)value=0;
    }
    void apply(XR::Input& in){
        if(!(in.armsActive||in.rightOnly))return; // require a tracked release
        filter(trigger,in.trigger[1],in.tabs&&in.tabDirection>0);
        filter(grip,in.squeeze[1],in.tabs&&in.tabDirection<0);
    }
};

struct Navigation {
    Pages pages;
    Mode mode=Mode::none;
    unsigned ready=0,held=0;
    bool centered[2]{};
    XrTime repeat=0,skipAt=0;
    bool skipHeld=false,confirmPending=false;
    static constexpr XrTime first=390000000,again=135000000,dialogueHold=240000000;
    static bool stereoFilm(Mode m){return m==Mode::cinema||m==Mode::dialogue;}

    // Processing an inactive action instead of a release would make the
    // same physical press confirm another item after focus/tracking returns.
    unsigned next(Mode current,XR::Input& in,XrTime time){
        if(current!=mode){
            // A dialogue and its cutaway can alternate while WB_SkipBox
            // is timing a single press. Only carry an edge already accepted
            // in that scene, never one from gameplay or a flat menu.
            const bool film=stereoFilm(mode)&&stereoFilm(current);
            const bool keep=film&&(skipHeld||confirmPending);
            const auto since=skipAt;
            *this={};
            mode=current;
            if(keep){skipHeld=true;skipAt=since;}
        }
        const unsigned active=in.uiActive|(in.menuActive?pause:0);
        const unsigned down=(in.uiFace|(in.menu?pause:0))&active;
        const unsigned edge=ready&down;
        ready=active&~down;
        unsigned dir=0;
        for(int i=0;i<2;++i){
            const auto v=in.sticks[i];
            if(!in.stickLive[i])centered[i]=false;
            else if(std::abs(v.x)<=neutral&&std::abs(v.y)<=neutral)centered[i]=true;
            if(centered[i]&&!dir&&(current!=Mode::tabs||i==0))dir=direction(v,held);
        }
        if(current==Mode::none)return 0;
        if(current==Mode::dialogue){
            // A short tap confirms on release. A held press only sends
            // Space, even when a subtitle window masks the skip widget.
            if(!(active&accept)||(down&(pause|back))||time<skipAt){
                confirmPending=skipHeld=false;
            }else if(down&accept){
                if(edge&accept){confirmPending=true;skipAt=time;}
                if(confirmPending&&time-skipAt>=dialogueHold){
                    confirmPending=false;skipHeld=true;skipAt=time;
                }
                if(skipHeld&&time-skipAt>=3000000000LL)skipHeld=false;
                held=0;centered[0]=centered[1]=false;
                return 0;
            }else{
                const bool confirm=confirmPending&&time-skipAt<dialogueHold;
                confirmPending=skipHeld=false;
                if(confirm)return VK_RETURN;
            }
            if(down&accept)return 0;
        }
        if(current==Mode::cinema||current==Mode::movie){
            // WB_SkipBox measures the continuous hold itself (normally 1 s).
            // A carried over from gameplay or a dialogue choice is not an edge.
            // Never drive the cursor, click, advance a choice, or auto-repeat.
            if(!(down&accept)||(down&(pause|back)))skipHeld=false;
            else if(edge&accept){skipHeld=true;skipAt=time;}
            else if(time<skipAt||time-skipAt>=3000000000LL)skipHeld=false;
            return (edge&(pause|back))&&!(down&accept)?VK_ESCAPE:0;
        }
        if(current==Mode::game){
            // A or B held over a mode switch must not cause pickup or reload.
            // Retain genuine held gameplay buttons after their first edge.
            playable=(playable|ready)&active;
            in.face&=playable;
            if(!centered[0]&&!centered[1])in.sticksActive=false;
            else for(int i=0;i<2;++i)if(!centered[i])in.sticks[i]={};
            // Same split as the Quest layout in 0.0.49. Do not start a
            // pause on the way to the map, or re-open it on release.
            if(!in.menuActive)menuPending=false;
            if(edge&pause){menuAt=time;menuPending=true;}
            if(menuPending){
                if(time-menuAt>=500000000){menuPending=false;return 'M';}
                if(!in.menu){menuPending=false;return VK_ESCAPE;}
            }
            return 0;
        }
        if(edge&(pause|back|accept)){
            held=0;centered[0]=centered[1]=false;
            if((edge&(pause|back))&&(edge&accept))return 0;
            return edge&accept?VK_RETURN:VK_ESCAPE;
        }
        if(down&(pause|back|accept))dir=0;
        if(dir!=held){
            held=dir;
            repeat=time+first;
            return dir;
        }
        if(held&&time>=repeat){
            repeat=time+again;
            return held;
        }
        return 0;
    }
private:
    unsigned playable=0;
    XrTime menuAt=0;
    bool menuPending=false;
};
}
