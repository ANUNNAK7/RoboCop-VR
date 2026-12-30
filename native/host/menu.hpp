#pragma once
#include "channel.hpp"
#include "theater.hpp"
#include "menu_logic.hpp"

namespace host {
struct MenuRouter {
    bool capturedInput=false;
    std::wstring path;
    uint32_t token=0;
    HANDLE changed=INVALID_HANDLE_VALUE;
    XrTime refresh=0,previous=0;
    ui::Signal signal;
    ui::Navigation nav;
    ui::Pulses pulses;
    ui::PageCarry pageCarry;
    // Only the window which got Space down may get the matching up.
    // The up must work even when that specific game lost foreground focus.
    HWND skipWindow=nullptr;
    DWORD skipPid=0;
    static LPARAM spaceBits(){return 1|(LPARAM(MapVirtualKeyW(VK_SPACE,MAPVK_VK_TO_VSC)&255)<<16);}
    void releaseSkip() noexcept {
        if(!skipWindow)return;
        const HWND w=skipWindow;
        skipWindow=nullptr;
        if(skipPid&&wgc::owner(w)==skipPid){
            const LPARAM up=spaceBits()|LPARAM(0xC0000000u);
            if(!PostMessageW(w,WM_KEYUP,VK_SPACE,up)&&wgc::owner(w)==skipPid)
                SendMessageTimeoutW(w,WM_KEYUP,VK_SPACE,up,SMTO_ABORTIFHUNG,10,nullptr);
        }
        skipPid=0;
        report("UI skip release");
    }
    void syncSkip(const GameWindow& game){
        if(!nav.skipHeld){releaseSkip();return;}
        if(skipWindow){
            if(skipWindow!=game.hwnd||skipPid!=game.pid){releaseSkip();nav.skipHeld=false;}
            return;
        }
        // Re-read once on the down edge in case a stale film signal
        // survived the end of the scene. Space is also the gameplay dash.
        auto now=read();
        if(now.mode==ui::Mode::none)return; // retry on a transient truncate/write
        if(!(ui::Navigation::stereoFilm(nav.mode)&&ui::Navigation::stereoFilm(now.mode))&&
           !(nav.mode==ui::Mode::movie&&now.movie)){nav.skipHeld=false;return;}
        GameWindow check;
        check.file=game.file;
        if(!target(game)||!check.matches(game.hwnd)||check.pid!=game.pid||!target(game)||
           !PostMessageW(game.hwnd,WM_KEYDOWN,VK_SPACE,spaceBits())){
            nav.skipHeld=false;return;
        }
        skipWindow=game.hwnd;skipPid=game.pid;
        report("UI skip hold");
    }
    bool waitingForGame=false;
    float carryX=0,carryY=0;
    MenuRouter()=default;
    MenuRouter(const MenuRouter&)=delete;
    ~MenuRouter(){releaseSkip();if(changed!=INVALID_HANDLE_VALUE)FindCloseChangeNotification(changed);}

    void open(const std::wstring& file,uint32_t owner){
        token=owner;
        const auto dir=modDirectory(file)+L"\\QA";
        path=dir+L"\\state.txt";
        changed=FindFirstChangeNotificationW(dir.c_str(),FALSE,
                    FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_FILE_NAME);
    }
    void reset(){
        releaseSkip();
        if(previous||nav.mode!=ui::Mode::none){
            nav={};pulses={};previous=0;
            signal={};refresh=0;
            carryX=carryY=0;
        }
    }
    ui::Signal read()const{
        auto f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                          nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(f==INVALID_HANDLE_VALUE)return {};
        char line[96];DWORD count=0;
        BY_HANDLE_FILE_INFORMATION info{};
        const bool ok=GetFileInformationByHandle(f,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
            &&info.nNumberOfLinks==1&&!info.nFileSizeHigh&&info.nFileSizeLow<sizeof(line)
            &&ReadFile(f,line,sizeof(line),&count,nullptr)&&count==info.nFileSizeLow;
        CloseHandle(f);
        return ok?ui::parse({line,count},token):ui::Signal{};
    }
    void poll(XrTime time){
        bool notify=false;
        if(changed!=INVALID_HANDLE_VALUE){
            const auto code=WaitForSingleObject(changed,0);
            notify=code==WAIT_OBJECT_0;
            if(code==WAIT_FAILED||(notify&&!FindNextChangeNotification(changed))){
                FindCloseChangeNotification(changed);
                changed=INVALID_HANDLE_VALUE;
            }
        }
        if(!notify&&time<refresh)return;
        // An empty read is possible during Lua's truncate/write pair.
        // Retry shortly, keeping the previous mode but never the old pulse.
        auto next=read();
        if(next.mode==ui::Mode::none){
            signal.action=nullptr;
            refresh=time+40000000;
        }else{
            signal=next;
            refresh=time+(changed==INVALID_HANDLE_VALUE?60000000:240000000);
        }
    }
    static bool target(const GameWindow& game){
        return game.hwnd&&GetForegroundWindow()==game.hwnd&&game.live()&&!IsIconic(game.hwnd);
    }
    // The PC front end in Rogue City does not focus a widget on arrow
    // keys. Keep the actual game cursor in sync (Slate polls its position).
    // Never click through to another process, even on focus changes.
    static bool point(const GameWindow& game,POINT& p,RECT& r){
        return target(game)&&GetClientRect(game.hwnd,&r)&&r.right>16&&r.bottom>16
            &&GetCursorPos(&p)&&ScreenToClient(game.hwnd,&p);
    }
    void cursor(const GameWindow& game,XrVector2f v,XrTime delta){
        const float u=std::sqrt(v.x*v.x+v.y*v.y);
        if(!(u>.19f&&u<1.6f)||delta<=0){carryX=carryY=0;return;}
        POINT p{};RECT r{};
        if(!point(game,p,r))return;
        const float q=(std::min(u,1.f)-.19f)/.81f;
        const float speed=r.bottom*1.35f*q*(.12f+.88f*q)*std::min(.04f,delta*1e-9f)/u;
        carryX+=speed*v.x;carryY-=speed*v.y;
        LONG dx=LONG(carryX),dy=LONG(carryY);
        carryX-=dx;carryY-=dy;
        if(!dx&&!dy)return;
        p.x=std::clamp(p.x+dx,2L,r.right-3);
        p.y=std::clamp(p.y+dy,2L,r.bottom-3);
        if(ClientToScreen(game.hwnd,&p)&&target(game)&&WindowFromPoint(p)==game.hwnd)
            SetCursorPos(p.x,p.y);
    }
    static bool tap(const GameWindow& game,unsigned key,bool pointerMenu){
        // Reconfirm the exact executable on each pulse. Post the complete
        // down/up pair to this HWND. No global input or change of focus.
        GameWindow check;
        check.file=game.file;
        if(!target(game)||!check.matches(game.hwnd)||check.pid!=game.pid||!target(game))return false;
        UINT down=WM_KEYDOWN,up=WM_KEYUP;
        WPARAM button=key,released=key;
        LPARAM press=1|(LPARAM(MapVirtualKeyW(key,MAPVK_VK_TO_VSC)&255)<<16);
        if(key>=VK_LEFT&&key<=VK_DOWN)press|=1<<24;
        LPARAM release=press|LPARAM(0xC0000000u);
        if(pointerMenu&&(key==VK_LBUTTON||key==VK_UP||key==VK_DOWN)){
            RECT r{};POINT p{};
            if(!point(game,p,r)||!PtInRect(&r,p))return false;
            press=release=MAKELPARAM(p.x,p.y);
            if(!ClientToScreen(game.hwnd,&p)||WindowFromPoint(p)!=game.hwnd||!target(game))return false;
            if(key!=VK_LBUTTON)return PostMessageW(game.hwnd,WM_MOUSEWHEEL,
                MAKEWPARAM(0,key==VK_UP?WHEEL_DELTA:-WHEEL_DELTA),MAKELPARAM(p.x,p.y))!=FALSE;
            down=WM_LBUTTONDOWN;up=WM_LBUTTONUP;button=MK_LBUTTON;released=0;
        }else if(key==VK_MBUTTON){
            RECT r{};
            if(!GetClientRect(game.hwnd,&r))return false;
            down=WM_MBUTTONDOWN;up=WM_MBUTTONUP;
            button=MK_MBUTTON;released=0;
            press=release=MAKELPARAM(r.right/2,r.bottom/2);
        }
        if(!PostMessageW(game.hwnd,down,button,press))return false;
        if(!PostMessageW(game.hwnd,up,released,release)){
            // Avoid leaving a down event queued alone at the message limit.
            if(!target(game))return false;
            return SendMessageTimeoutW(game.hwnd,up,released,release,SMTO_ABORTIFHUNG,10,nullptr)!=0;
        }
        return true;
    }
    static void suppress(XR::Input& input){
        input.face=0;
        input.armsActive=input.rightOnly=input.sticksActive=false;
        input.squeeze[0]=input.squeeze[1]=input.trigger[0]=input.trigger[1]=0;
    }
    void route(const XR& x,const Theater& screen,XR::Input& input,XrTime time,
               bool paired,bool hidden,uint32_t seq){
        if(!x.menuControls){reset();return;}
        if(!x.focused||!input.menuInput||hidden||!screen.captured||screen.ended||input.recenter){
            suppress(input);reset();return;
        }
        if(!target(screen.game)){
            if(!waitingForGame)report("UI waiting for foreground game");
            waitingForGame=true;
            suppress(input);reset();return;
        }
        waitingForGame=false;
        if(previous&&(time<=previous||time-previous>180000000))reset();
        auto delta=previous?time-previous:0;
        previous=time;
        poll(time);
        auto mode=paired?ui::Mode::game:ui::Mode::menu;
        // During loading the marker may lag the actual UI by a few frames.
        if(signal.tabs&&!paired)mode=ui::Mode::tabs;
        else if(signal.mode==ui::Mode::dialogue||signal.mode==ui::Mode::cinema)mode=signal.mode;
        else if(signal.movie&&!paired)mode=ui::Mode::movie;
        else if(signal.mode!=ui::Mode::none&&signal.mode!=mode)mode=ui::Mode::none;
        if(mode!=nav.mode){
            pulses={};
            carryX=carryY=0;
            // Drop messages that predate a focus change or the first game
            // tick after leaving the menu, even if the sequence did not move.
            pulses.last=seq;
            if(mode==ui::Mode::menu)report("UI menu");
            if(mode==ui::Mode::tabs)report("UI intranet");
            if(mode==ui::Mode::cinema)report("UI cut");
            if(mode==ui::Mode::movie)report("UI movie");
            if(mode==ui::Mode::dialogue)report("UI dialogue");
            if(mode==ui::Mode::game)report("UI game");
        }
        if(capturedInput){
            releaseSkip();suppress(input);nav={};pulses.last=seq;
            return;
        }
        unsigned action=nav.next(mode,input,time);
        syncSkip(screen.game);
        const bool tabs=mode==ui::Mode::tabs;
        const bool pointerMenu=mode==ui::Mode::menu||tabs;
        if(tabs)nav.pages.update(input,time,seq+1);
        pageCarry.apply(input);
        if(pointerMenu){
            // Intranet ignores keyboard focus navigation on some pages.
            // Its right stick and the mouse share the actual Slate cursor.
            const int pointer=tabs?1:0,scroll=1-pointer;
            if(!action||action>=VK_LEFT){
                if(nav.centered[pointer]&&input.stickLive[pointer])cursor(screen.game,input.sticks[pointer],delta);
                if(!nav.centered[scroll]||!input.stickLive[scroll]||
                   ui::direction(input.sticks[scroll],nav.held)!=action||input.tabDirection)action=0;
            }
            if(action==VK_RETURN)action=VK_LBUTTON;
        }
        const auto* command=mode==ui::Mode::game?pulses.next(signal,seq,time):nullptr;
        if(mode!=ui::Mode::game||action)suppress(input);
        if(!action&&!command)return;
        const auto key=action?action:command->key;
        bool sent=tap(screen.game,key,pointerMenu);
        std::printf("UI %s key=%u %s\n",action?"nav":command->name,key,sent?"posted":"skipped");
        std::fflush(stdout);
    }
};
}
