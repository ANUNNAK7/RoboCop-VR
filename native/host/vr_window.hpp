#pragma once
#include "theater.hpp"
namespace host {

// Increase the actual game backbuffer. A larger XR swapchain alone cannot
// recover samples already lost when Slate packs both eyes into the window.
// Only the foreground Steam game verified by GameWindow may opt in.
struct VrWindow {
    HWND owner{};
    DWORD pid=0;
    RECT original{};
    SIZE requested{};
    bool tried=false,backoff=false;
    Clock::time_point changed{},since{};
    static SIZE surface(unsigned size){
        if(size>=2560)return {5120,2880};
        if(size>=2048)return {4224,2376};
        if(size>=1792)return {3648,2052};
        if(size>=1536)return {3072,1728};
        return {};
    }
    static SIZE fit(unsigned size,unsigned w,unsigned h){
        const auto goal=surface(size);
        // The game can constrain its Slate canvas after a resize. A wider
        // aspect moved the sync strip out of the header reader in L01.
        // Keep 16:9 even when the XR system caps the double-wide buffer.
        if(w<1280||h<720)return {};
        const long units=std::min(goal.cx/32,long(std::min(w/32,h/18)));
        return {32*units,18*units};
    }
    struct Plan { unsigned w=1536,h=1536; SIZE window{}; };
    static constexpr SIZE familySurface(unsigned w,unsigned h){
        const auto units=std::max((w+15)/16,(h*1000u+17531)/17532);
        return {LONG(units*32),LONG(units*18)};
    }
    // At 100 degrees horizontally the fixed RC projection spreads the
    // samples across a wider cone than the old asymmetric Direct views.
    // Keep the 16:9 canvas: the marker otherwise moves into the letterbox.
    static SIZE familyTarget(unsigned w,unsigned h,bool rc){
        auto size=familySurface(w,h);
        wchar_t value[2]{};
#ifdef RCVR_TEST_SPECTATOR
        if(rc&&_wgetenv(L"RCVR_QA_BALANCE")){
            const LONG units=(size.cx/32*27+21)/22;
            return {units*32,units*12};
        }
#endif
        if(rc&&GetEnvironmentVariableW(L"RCVR_FAMILY_DENSITY",value,2)==1&&value[0]==L'1'){
            const LONG units=(size.cx/32*27+21)/22;
            size={units*32,units*18};
        }
        return size;
    }
    static Plan choose(unsigned preset,const XR& x){
        const unsigned sw=x.surfaceLimitW,sh=x.surfaceLimitH;
        const bool detail=preset==125;
        const bool full=preset==100||preset==110||detail;
        if(preset&&!full)return {preset,preset,fit(preset,sw,sh)};
        // The layout is symmetric in pixel density, not necessarily square.
        // Query at session entry only: changing camera size destroys UE
        // view history, the body generation and active weapon contacts.
        const Plan fallback{1536,1536,fit(1536,sw,sh)};
        const auto& l=x.eyes[0];const auto& r=x.eyes[1];
        const unsigned w=std::max(l.recommendedImageRectWidth,r.recommendedImageRectWidth);
        const unsigned h=std::max(l.recommendedImageRectHeight,r.recommendedImageRectHeight);
        if(!l.recommendedImageRectWidth||!l.recommendedImageRectHeight||
           !r.recommendedImageRectWidth||!r.recommendedImageRectHeight||
           w<960||h<960||w>16384||h>16384||w>h*1.5||h>w*1.5)return fallback;
        // Bound each view by the runtime caps and the footprint of both
        // packed eyes. The camera budget is based on the 16/17 WGC tests.
        auto cap=[](unsigned current,unsigned limit){return limit?std::min(current,limit):current;};
        const auto maxWidth=cap(cap(sw/2,l.maxImageRectWidth),r.maxImageRectWidth);
        const auto maxHeight=cap(cap(sh,l.maxImageRectHeight),r.maxImageRectHeight);
        if(preset==110){
            if(maxWidth<1156||maxHeight<962)return fallback;
            const double scale=std::min({1.10,double(std::min(2560u,maxWidth)-4)/w,
                double(std::min(2560u,maxHeight)-2)/h});
            unsigned cw=unsigned(w*scale)/16*16,ch=unsigned(h*scale)/16*16;
            if(cw<1152||ch<960)return fallback;
            return {cw,ch,{}};
        }
        if(detail){
            // Direct has no 16:9 desktop constraint. Preserve the headset
            // aspect and budget the right eye's two calibration columns.
            if(maxWidth<1156||maxHeight<962)return fallback;
            double scale=std::min({1.25, std::sqrt(8700000./(double(w)*h)),
                double(std::min(3072u,maxWidth)-3)/w,double(std::min(3072u,maxHeight)-1)/h});
            unsigned cw=unsigned(w*scale)/16*16,ch=unsigned(h*scale)/16*16;
            if(cw<1152||ch<960)return fallback;
            return {cw,ch,{}};
        }
        const unsigned maxUnits=std::min({maxWidth/16,maxHeight/18,160u});
        if(maxUnits<60)return fallback;
        // XR 100% respects both runtime limits and the packed transport. No dynamic scaling.
        const double scale=std::min({1.0,full?1.0:1920./std::sqrt(double(w)*h),
                                     2560./w,2560./h,maxUnits*16*.98/w,maxUnits*18*.956/h});
        unsigned cw=unsigned(w*scale)/16*16,ch=unsigned(h*scale)/16*16;
        if(cw<960||ch<960)return fallback;
        const long units=long(std::ceil(std::max(cw/(16*.98),ch/(18*.956))));
        return {cw,ch,{units*32,units*18}};
    }
    static bool resize(HWND w,int width,int height){
        return SetWindowPos(w,nullptr,0,0,width,height,
            SWP_NOMOVE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE|
            SWP_ASYNCWINDOWPOS|SWP_NOSENDCHANGING)!=FALSE;
    }
    void restore(){
        if(!owner)return;
        RECT r{};
        if(wgc::owner(owner)==pid && !IsIconic(owner) && !IsZoomed(owner)
           && GetWindowRect(owner,&r) && r.right-r.left==requested.cx && r.bottom-r.top==requested.cy){
            resize(owner,original.right-original.left,original.bottom-original.top);
            report("SURFACE restored");
        }
        owner=nullptr;
    }
    // The UE5.4 game can render in logical pixels while GetClientRect is
    // physical. Measure both dimensions from the same unresized surface.
    // Avoid assuming a process-wide DPI or changing the user's settings.
    static constexpr SIZE clientTarget(SIZE goal,SIZE client,SIZE image){
        if(image.cx<320||image.cy<200||client.cx<=image.cx||client.cy<=image.cy)return goal;
        const auto dx=static_cast<int64_t>(client.cx)*image.cy;
        const auto dy=static_cast<int64_t>(client.cy)*image.cx;
        if(dx*100<dy*99||dx*100>dy*101||client.cx>2*image.cx||client.cx*2<image.cx)return goal;
        auto scale=[](LONG target,LONG window,LONG source){
            return LONG((int64_t(target)*window+source/2)/source);
        };
        return {scale(goal.cx,client.cx,image.cx),scale(goal.cy,client.cy,image.cy)};
    }
    void update(const GameWindow& game,bool stereo,SIZE goal,const XR& x,SIZE measured={}){
        auto now=Clock::now();
        if(!stereo){
            since={};
            if(!owner || now-changed>std::chrono::milliseconds(750)){
                if(owner&&now-changed<std::chrono::seconds(2)&&x.focused){
                    // A rejected size must not continually bounce the window
                    // between stereo and mono and reset the player's arms.
                    backoff=true;
                    report("SURFACE unstable, preserving desktop size");
                }
                restore();tried=false;
            }
            return;
        }
        if(tried||backoff||!goal.cx||!game.hwnd)return;
        if(since==Clock::time_point{}){since=now;return;}
        if(now-since<std::chrono::milliseconds(300)||now-changed<std::chrono::seconds(2))return;
        if(!game.live()||IsIconic(game.hwnd)||IsZoomed(game.hwnd)||GetForegroundWindow()!=game.hwnd)return;
        tried=true;
        RECT r{};
        if(!GetClientRect(game.hwnd,&r)||!GetWindowRect(game.hwnd,&original))return;
        if(measured.cx&&measured.cy){
            auto client=clientTarget(goal,{r.right,r.bottom},measured);
            std::printf("FAMILY scale client=%ldx%ld source=%ldx%ld target=%ldx%ld\n",
                r.right,r.bottom,measured.cx,measured.cy,client.cx,client.cy);
            goal=client;
        }
        if(!goal.cx||!goal.cy||(r.right>=goal.cx && r.bottom>=goal.cy))return;
        GameWindow check;check.file=game.file;
        if(!check.matches(game.hwnd)||game.pid!=check.pid)return;
        requested={original.right-original.left+goal.cx-r.right,
                   original.bottom-original.top+goal.cy-r.bottom};
        if(resize(game.hwnd,requested.cx,requested.cy)){
            owner=game.hwnd;pid=game.pid;changed=now;
            std::printf("SURFACE requested %ld %ld\n",goal.cx,goal.cy);
        }
    }
    ~VrWindow(){restore();}
};
static_assert(VrWindow::clientTarget({4224,2376},{1920,1080},{1536,864}).cx==5280);
static_assert(VrWindow::clientTarget({4224,2376},{1920,1080},{1536,864}).cy==2970);
static_assert(VrWindow::clientTarget({4224,2376},{1920,1080},{1920,1080}).cx==4224);
static_assert(VrWindow::clientTarget({4224,2376},{1920,1080},{1024,768}).cx==4224);
}
