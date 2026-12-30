#pragma once
#include "loading.hpp"
#include "timing.hpp"
#include "../screen/capture.hpp"

namespace host {
inline bool gameFile(const std::wstring& game,const std::wstring& file){
    if(game!=L"rc"&&game!=L"ub")return false;
    const std::wstring suffix=game==L"rc" ?
        L"\\Game\\Binaries\\Win64\\RoboCop-Win64-Shipping.exe":
        L"\\Game\\Binaries\\Win64\\RoboCopUnfinishedBusiness-Win64-Shipping.exe";
    return file.size()>suffix.size()+3 && file[1]==L':' && file[2]==L'\\' &&
        !_wcsicmp(file.c_str()+file.size()-suffix.size(),suffix.c_str());
}
struct GameWindow {
    std::wstring file;
    HWND hwnd{};
    DWORD pid=0;
    bool matches(HWND w){
        if(!IsWindowVisible(w)||IsIconic(w)||GetWindow(w,GW_OWNER))return false;
        wchar_t cls[96]{};
        if(!GetClassNameW(w,cls,96)||_wcsicmp(cls,L"UnrealWindow"))return false;
        RECT rect{};
        if(!GetClientRect(w,&rect)||rect.right<320||rect.bottom<200)return false;
        DWORD id=wgc::owner(w);
        if(!id)return false;
        auto proc=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
        if(!proc)return false;
        wchar_t actual[4096];DWORD n=4096;
        bool ok=QueryFullProcessImageNameW(proc,0,actual,&n)&&!_wcsicmp(actual,file.c_str());
        CloseHandle(proc);
        if(!ok||wgc::owner(w)!=id)return false;
        pid=id;hwnd=w;
        return true;
    }
    static BOOL CALLBACK pick(HWND w,LPARAM data){
        return !reinterpret_cast<GameWindow*>(data)->matches(w);
    }
    void find(){EnumWindows(pick,reinterpret_cast<LPARAM>(this));}
    bool live()const{return pid&&hwnd&&wgc::owner(hwnd)==pid;}
};
struct Anchor {
    Pose center{};
    XrTime held=0;
    bool valid=false,latched=false;
    bool update(const XR::Input& input,XrTime time,bool reset){
        if(reset)valid=false;
        if(!input.frame.head.valid){held=0;return false;}
        // Two grips now support long weapons. Recenter in game with both stick clicks.
        const bool pair=input.game?input.recenter:input.squeeze[0]>.82f&&input.squeeze[1]>.82f;
        if(!pair){held=0;latched=false;}
        if(pair&&!held)held=time;
        const bool recenter=held&&!latched&&time-held>=800000000;
        if(!valid||recenter){
            center={input.frame.head.pose.p,detail::spin({0,0,1},detail::radians(input.frame.yawDeg))};
            valid=true;
            if(recenter)latched=true;
            return true;
        }
        return false;
    }
    XrPosef panel()const{
        Pose t=center;
        t.p=t.p+rotate(t.q,{240,0,-12});
        return xrPose(toXR(t));
    }
};

// A transient loot/tutorial window can open while looking away from the
// original menu. Place it once at entry and keep it still while reading.
// The game cursor remains in client coordinates on the full original image.
struct PopupPanel {
    bool placed=false;
    XrPosef pose{};
    void fit(XrCompositionLayerQuad& quad,const XR::Input& input){
        if(!placed){
            Pose center{input.frame.head.pose.p,detail::spin({0,0,1},detail::radians(input.frame.yawDeg))};
            center.p=center.p+rotate(center.q,{275,0,-12});
            pose=xrPose(toXR(center));
            placed=true;
        }
        quad.pose=pose;
        const float aspect=float(quad.subImage.imageRect.extent.width)/float(quad.subImage.imageRect.extent.height);
        quad.size.width=std::min(3.35f,2.04f*aspect);
        quad.size.height=quad.size.width/aspect;
    }
};

// Place the screen in front of the player at the start of the sequence.
// Only reset it on exit or recenter. A cut, a new subtitle, a resize and
// a turn of the head must not move it. This is one plane in LOCAL space.
struct CinemaPanel {
    bool placed=false,packed=false;
    XrPosef pose{};
    void fit(XrCompositionLayerQuad& quad,const XR::Input& input,float directorAspect){
        if(!placed){
            Pose center=yawAnchor(input.frame.head.pose.p,input.frame.yawDeg);
            center.p=center.p+rotate(center.q,{245,0,-5});
            pose=xrPose(toXR(center));
            placed=true;
        }
        quad.pose=pose;
        quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        auto& rect=quad.subImage.imageRect;
        // Family still renders two views in an unmarked director frame.
        // Show the entire right view, including the game's letterbox and
        // repositioned Slate text. Movies and classic use the whole image.
        if(packed){
            rect.extent.width/=2;
            rect.offset.x+=rect.extent.width;
        }
        const float aspect=packed?directorAspect:float(rect.extent.width)/rect.extent.height;
        quad.size.width=std::min(5.2f,3.9f*aspect);
        quad.size.height=quad.size.width/aspect;
    }
};

struct Theater {
    GameWindow game;
    Capture source;
    Blit blit;
    Swap screen;
    bool captured=false, ended=false,windowCapture=false;
    Clock::time_point started=Clock::now(),search{},changed{};
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    void welcome(XR& x){
        TitleCard card;
        auto tex=card.make(x.gfx,gameFile(L"ub",game.file));
        screen.make(x,card.width,card.height,false);
        screen.draw([&](Surface& s,ID3D11Texture2D* dst){blit.copy(x.gfx,tex.p,dst,s,x.format);});
    }
    bool locate(){
        const auto now=Clock::now();
        if(!game.hwnd){
            if(now-started>std::chrono::minutes(3))fail("Game window not found");
            if(now<search)return false;
            search=now+std::chrono::milliseconds(400);
            game.find();
            if(!game.hwnd)return false;
        }
        if(!game.live()){ended=true;return false;}
        if(IsIconic(game.hwnd)){changed=now;return false;}
        return true;
    }
    ID3D11Texture2D* poll(XR& x){
        if(!locate())return nullptr;
        const auto now=Clock::now();
        if(!windowCapture){
            if(!source.start(game.hwnd,x.gfx.device.p))fail(source.error());
            windowCapture=true;
            if(!game.live())fail("Game window changed");
            changed=now;
        }
        auto* img=source.poll();
        if(!img){
            if(*source.error())fail(source.error());
            if(now-changed>std::chrono::seconds(25))fail("Game image unavailable. Try borderless mode.");
            return nullptr;
        }
        changed=now;
        return img;
    }
    bool copy(XR& x,GpuTimer& timer,ID3D11Texture2D* img,
              const D3D11_TEXTURE2D_DESC* known=nullptr,const D3D11_VIEWPORT* region=nullptr,
              const Aperture* mask=nullptr){
        if(!img)return false;
        D3D11_TEXTURE2D_DESC d{};
        if(known)d=*known;else img->GetDesc(&d);
        if(!d.Width||!d.Height)return false;
        if(d.Width!=screen.w||d.Height!=screen.h)screen.make(x,d.Width,d.Height,false);
        screen.draw([&](Surface& s,ID3D11Texture2D* dst){
            timer.start(x.gfx);
            blit.copy(x.gfx,img,dst,s,x.format,&d,region,mask);
            timer.stop(x.gfx);
        });
        if(!captured){captured=true;report("CAPTURED");}
        return true;
    }
    bool update(XR& x,GpuTimer& timer){return copy(x,timer,poll(x));}
    const XrCompositionLayerBaseHeader* layer(XR& x,const Anchor& anchor){
        if(!screen.chain||!anchor.valid||ended||(game.hwnd&&IsIconic(game.hwnd)))return nullptr;
        quad.space=x.local;
        quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        quad.subImage=screen.layer();
        quad.pose=anchor.panel();
        const float aspect=float(screen.w)/float(screen.h);
        quad.size.width=captured?std::min(4.4f,2.7f*aspect):2.35f;
        quad.size.height=quad.size.width/aspect;
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
    }
};
}
