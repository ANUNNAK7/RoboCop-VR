#pragma once
#include "theater.hpp"
#include <atomic>
#include <cmath>

namespace host {
namespace mirror_detail {
struct Size {UINT w,h;};
inline bool familyEnabled()noexcept{
    // Benchmarking switch. A missing or malformed setting keeps the
    // spectator view on, independently of the headset's resolution.
    wchar_t flag[2]{};
    return GetEnvironmentVariableW(L"RCVR_FAMILY_MIRROR",flag,2)!=1||flag[0]!=L'0';
}
// Only the local spectator swapchain is this size. The window still covers
// the visible game client, and both eye crops keep their original resolution.
inline Size outputSize(UINT w,UINT h)noexcept{
    if(!w||!h)return {};
    const double scale=std::min({1.,1280./w,720./h});
    return {UINT(std::max(1L,std::lround(w*scale))),UINT(std::max(1L,std::lround(h*scale)))};
}
struct Cadence {
    static unsigned preference() noexcept {
        wchar_t value[3]{};
        if(GetEnvironmentVariableW(L"RCVR_MIRROR_HZ",value,3)!=2)return 30;
        for(unsigned rate:{36u,60u,72u})
            if(value[0]==L'0'+rate/10&&value[1]==L'0'+rate%10)return rate;
        return 30;
    }
    unsigned hz=preference();
    Clock::time_point next{};
    bool due(Clock::time_point now)noexcept{
        if(now<next)return false;
        // Carry the fraction left by uneven game ticks. From 38 pairs/s
        // a fresh 33 ms delay after every draw would sample just 19/s.
        // After a stall, discard missed deadlines instead of catching up.
        const auto step=std::chrono::nanoseconds(1000000000/hz);
        next=(now-next>=step?now:next)+step;
        return true;
    }
};
struct UV {float x,y,w,h;};
// The flat cinema screen in XR also uses the entire right view. There
// is no head-tracked crop or pose row in these frames. Fit this view
// inside the monitor and keep the original cinematic aspect ratio.
inline bool director(UINT tw,UINT th,UV& uv)noexcept{
    if(tw<4||(tw&1u)||th<2)return false;
    uv={float(tw/2+.5)/tw,.5f/th,float(tw/2-1)/tw,float(th-1)/th};
    return true;
}
inline D3D11_VIEWPORT viewport(UINT w,UINT h,float panelAspect)noexcept{
    D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    if(panelAspect>0){
        vp.Width=std::min(float(w),h*panelAspect);
        vp.Height=std::min(float(h),w/panelAspect);
        vp.TopLeftX=(w-vp.Width)*.5f;
        vp.TopLeftY=(h-vp.Height)*.5f;
    }
    return vp;
}
// The two game views are squeezed into one surface. Fit in projection
// space, not in pixels of the packed texture. Bias down a little for hands.
inline bool framing(UINT tw,UINT th,const XrRect2Di& crop,const XrFovf& fov,
                    UINT w,UINT h,UV& uv,bool familyGameplay=false){
    const int x=crop.offset.x,y=crop.offset.y,cw=crop.extent.width,ch=crop.extent.height;
    if(!w||!h||x<0||y<0||cw<2||ch<2||UINT(x)+UINT(cw)>tw||UINT(y)+UINT(ch)>th)return false;
    const double l=std::tan(double(fov.angleLeft)),r=std::tan(double(fov.angleRight));
    const double t=std::tan(double(fov.angleUp)),b=std::tan(double(fov.angleDown));
    if(!(l<0&&r>0&&t>0&&b<0&&r-l<100&&t-b<100))return false;
    const double ratio=double(w)/h*(t-b)/(r-l);
    // The flat UE reticle straddles the seam on Family gameplay frames.
    // Reserve 3.2% of this eye on the seam side only. A narrow monitor
    // may already exclude it. Re-fit height in projection space.
    const double seam=familyGameplay?.032:0.;
    const double fw=std::min(1.-seam,ratio),fh=std::min(1.,(1.-seam)/ratio);
    const double u=std::clamp(-l/(r-l)-fw*.5,seam,std::max(seam,1.-fw));
    const double v=std::clamp(t/(t-b)-fh*.42,0.,1.-fh);
    // Keep even the outer bilinear taps in this eye, away from metadata.
    uv={float((x+.5+u*(cw-1))/tw),float((y+.5+v*(ch-1))/th),
        float(fw*(cw-1)/tw),float(fh*(ch-1)/th)};
    return true;
}
}

class Mirror {
#ifdef RCVR_TEST_MIRROR
    friend struct MirrorFixture;
#endif
    // Only the window lives on this thread. It must disappear on Alt+Tab,
    // even if xrWaitFrame or a game loading screen stalls the render loop.
    HWND game{};
    DWORD pid=0;
    HANDLE worker{},wake{};
    std::atomic<HWND> window{};
    std::atomic<ULONGLONG> deadline{0};
    std::atomic<DWORD> dimensions{0};
    std::atomic<bool> closing{false},visible{false};
    bool foreground()const{
        return game&&GetForegroundWindow()==game&&wgc::owner(game)==pid&&
               IsWindowVisible(game)&&!IsIconic(game);
    }
    // The game can rise above our window when Steam or a system overlay
    // returns focus. It need not become first in the desktop Z order.
    // Probe on the window thread only. Never activate the mirror.
    bool coveredByGame(HWND h)const{
        HWND above=h;
        for(unsigned n=0;n<32;++n){
            above=GetWindow(above,GW_HWNDPREV);
            if(!above||above==h)break;
            if(above==game)return true;
        }
        return false;
    }
    bool viewport(RECT& r)const{
        RECT client{};
        POINT origin{};
        MONITORINFO m{sizeof(m)};
        if(!foreground()||!GetClientRect(game,&client)||!ClientToScreen(game,&origin)||
           !GetMonitorInfoW(MonitorFromWindow(game,MONITOR_DEFAULTTONULL),&m))return false;
        OffsetRect(&client,origin.x,origin.y);
        // The WGC fallback may make the game larger than the monitor.
        return IntersectRect(&r,&client,&m.rcMonitor)&&r.right-r.left>=320&&r.bottom-r.top>=200;
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
        if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(msg==WM_NCHITTEST)return HTTRANSPARENT;
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_CLOSE){ShowWindow(h,SW_HIDE);return 0;}
        return DefWindowProcW(h,msg,wp,lp);
    }
    static DWORD WINAPI run(void* self){
        static_cast<Mirror*>(self)->pump();
        return 0;
    }
    void pump(){
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW c{};
        c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"RCVRMirror";
        if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
        constexpr DWORD style=WS_EX_NOACTIVATE|WS_EX_APPWINDOW|WS_EX_TRANSPARENT|WS_EX_LAYERED;
        HWND h=CreateWindowExW(style,c.lpszClassName,L"RCVR Mirror",WS_POPUP,
                              0,0,1,1,nullptr,nullptr,c.hInstance,nullptr);
        if(!h)return;
        // Layered + transparent passes clicks through across process boundaries.
        if(!SetLayeredWindowAttributes(h,0,255,LWA_ALPHA)){DestroyWindow(h);return;}
        RECT previous{};
        ULONGLONG checkAt=0;
        bool raised=false;
        window=h;
        while(!closing){
            MSG msg{};
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                if(msg.message==WM_QUIT){closing=true;break;}
                DispatchMessageW(&msg);
            }
            if(closing)break;
            RECT r{};
            const bool valid=viewport(r);
            const auto now=GetTickCount64();
            const bool show=valid&&deadline>now;
            if(valid&&!EqualRect(&r,&previous)){
                dimensions=MAKELONG(r.right-r.left,r.bottom-r.top);
            }
            if(show){
                const bool changed=!visible||!EqualRect(&r,&previous);
                if(changed||now>=checkAt){
                    checkAt=now+125;
                    const bool top=(GetWindowLongPtrW(game,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
                    if(changed||raised!=top||coveredByGame(h)){
                        const UINT flags=SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW;
                        const HWND order=top?HWND_TOPMOST:(raised?HWND_NOTOPMOST:HWND_TOP);
                        if(foreground()&&SetWindowPos(h,order,r.left,r.top,
                                                      r.right-r.left,r.bottom-r.top,flags)){
                            visible=true;previous=r;raised=top;
                        }
                    }
                }
            }else if(visible){
                ShowWindow(h,SW_HIDE);visible=false;
                if(raised){
                    SetWindowPos(h,HWND_NOTOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
                    raised=false;
                }
            }
            if(MsgWaitForMultipleObjectsEx(1,&wake,show?15:INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)
                    ==WAIT_FAILED)break;
        }
        visible=false;window=nullptr;
        DestroyWindow(h);
    }
    void start(const GameWindow& target){
        GameWindow check;check.file=target.file;
        if(!check.matches(target.hwnd)||check.pid!=target.pid)return;
        game=target.hwnd;pid=target.pid;
        wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(wake)worker=CreateThread(nullptr,0,run,this,0,nullptr);
        if(!worker)fail("mirror window");
    }

    Shader shader;
    Com<ID3D11SamplerState> filter;
    Com<ID3D11Buffer> constants;
    Com<IDXGISwapChain1> chain;
    Com<ID3D11RenderTargetView> color;
    Blit::DirectView inputs[Blit::cacheSlots];
    unsigned slot=0;
    UINT sourceWidth=0,sourceHeight=0;
    UINT width=0,height=0;
    mirror_detail::UV previousUV{};
    mirror_detail::Cadence cadence;
    bool disabled=false,reported=false,deferred=false,pending=false;
    unsigned shown=0,busy=0;

    // Called only on the rendering thread. A view keeps its whole WGC
    // texture alive even after the underlying frame queue has been resized.
    void clearInputs()noexcept{
        if(!sourceWidth)return;
        for(auto& input:inputs){input.view.reset();input.source=nullptr;}
        sourceWidth=sourceHeight=slot=0;
    }

    void prepare(Graphics& g){
        if(constants)return;
        shader.init(g,R"(
            cbuffer Crop : register(b0) { float4 rect; };
            Texture2D<float4> img : register(t0);
            SamplerState linearClamp : register(s0);
            struct Vertex {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
            Vertex vs(uint id:SV_VertexID){
                float2 p=float2(id==1?2:0,id==2?2:0);
                Vertex o;
                o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);
                o.uv=rect.xy+p*rect.zw;
                return o;
            }
            float4 ps(Vertex i):SV_Target {
                return float4(img.SampleLevel(linearClamp,i.uv,0).rgb,1);
            }
        )");
        D3D11_SAMPLER_DESC sm{};
        sm.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sm.AddressU=sm.AddressV=sm.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.ComparisonFunc=D3D11_COMPARISON_NEVER;sm.MaxAnisotropy=1;
        hr(g.device->CreateSamplerState(&sm,filter.put()),"mirror sampler");
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=sizeof(previousUV);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        hr(g.device->CreateBuffer(&cb,nullptr,constants.put()),"mirror constants");
    }
    void init(Graphics& g,HWND h,UINT w,UINT heightPx){
        prepare(g);
        Com<IDXGIDevice> dev;Com<IDXGIAdapter> adapter;Com<IDXGIFactory2> factory;
        hr(g.device->QueryInterface(IID_PPV_ARGS(dev.put())),"mirror DXGI");
        hr(dev->GetAdapter(adapter.put()),"mirror adapter");
        hr(adapter->GetParent(IID_PPV_ARGS(factory.put())),"mirror factory");
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width=w;d.Height=heightPx;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count=1;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        // A layered click-through HWND needs the redirected blt model.
        d.BufferCount=2;d.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
        d.Scaling=DXGI_SCALING_STRETCH;
        hr(factory->CreateSwapChainForHwnd(g.device.p,h,&d,nullptr,nullptr,chain.put()),"mirror chain");
        factory->MakeWindowAssociation(h,DXGI_MWA_NO_WINDOW_CHANGES|DXGI_MWA_NO_ALT_ENTER);
    }
    void draw(Graphics& g,HWND h,ID3D11Texture2D* src,UINT w,UINT hgt,const mirror_detail::UV& uv,float panelAspect){
        if(!chain)init(g,h,w,hgt);
        if(width!=w||height!=hgt){
            if(color){
                color.reset();
                hr(chain->ResizeBuffers(0,w,hgt,DXGI_FORMAT_UNKNOWN,0),"mirror resize");
            }
            Com<ID3D11Texture2D> dst;
            hr(chain->GetBuffer(0,IID_PPV_ARGS(dst.put())),"mirror buffer");
            hr(g.device->CreateRenderTargetView(dst.p,nullptr,color.put()),"mirror target");
            width=w;height=hgt;
            std::printf("MIRROR_SIZE %u %u\n",width,height);
            std::fflush(stdout);
        }
        render(g,src,w,hgt,uv,panelAspect);
#ifdef RCVR_TEST_SPECTATOR
        tests::spectator(g,chain.p,w,hgt);
#endif
        pending=true;
        if(!deferred)present();
    }
    void render(Graphics& g,ID3D11Texture2D* src,UINT w,UINT hgt,const mirror_detail::UV& uv,float panelAspect){
        ID3D11ShaderResourceView* input=nullptr;
        for(auto& v:inputs)if(v.source==src){input=v.view.p;break;}
        if(!input){
            auto& v=inputs[slot++%Blit::cacheSlots];
            hr(g.device->CreateShaderResourceView(src,nullptr,v.view.put()),"mirror source");
            v.source=src;input=v.view.p;
        }
        auto* ctx=g.context.p;
        if(std::memcmp(&previousUV,&uv,sizeof(uv))){
            previousUV=uv;
            ctx->UpdateSubresource(constants.p,0,nullptr,&uv,0,0);
        }
        const auto vp=mirror_detail::viewport(w,hgt,panelAspect);
        if(panelAspect>0){
            constexpr float black[]={0,0,0,1};
            ctx->ClearRenderTargetView(color.p,black);
        }
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&color.p,nullptr);
        shader.bind(g);ctx->IASetInputLayout(nullptr);
        ctx->VSSetConstantBuffers(0,1,&constants.p);
        ctx->PSSetSamplers(0,1,&filter.p);
        ctx->PSSetShaderResources(0,1,&input);
        ctx->Draw(3,0);
        input=nullptr;ctx->PSSetShaderResources(0,1,&input);
        ID3D11Buffer* none=nullptr;ctx->VSSetConstantBuffers(0,1,&none);
        ID3D11SamplerState* empty=nullptr;ctx->PSSetSamplers(0,1,&empty);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
public:
    unsigned refreshLimit()const noexcept{return cadence.hz;}
    Mirror()=default;
    Mirror(const Mirror&)=delete;
    ~Mirror(){
        hide();
        if(deferred){
            std::printf("MIRROR_STATS presented=%u busy=%u\n",shown,busy);
            std::fflush(stdout);
        }
        color.reset();chain.reset();
        closing=true;
        if(wake)SetEvent(wake);
        if(worker){WaitForSingleObject(worker,INFINITE);CloseHandle(worker);}
        if(wake)CloseHandle(wake);
    }
    void hide()noexcept{
        pending=false;
        if(deadline.exchange(0)&&wake)SetEvent(wake);
        cadence.next={};
        clearInputs();
    }
    // Compile once before the live pose channel starts. Rendering samples
    // the already-owned source before the D3D11 read fence. Present uses
    // only the small private swapchain after xrEndFrame, never that source.
    void prepareFamily(Graphics& g)noexcept{
        deferred=true;
        try{prepare(g);}
        catch(...){disabled=true;report("MIRROR disabled shader");}
    }
    void present()noexcept{
        if(!pending)return;
        pending=false;
        if(!foreground()){hide();return;}
        const auto status=chain->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
        if(status==DXGI_ERROR_WAS_STILL_DRAWING){++busy;return;}
        if(FAILED(status)){
            hide();disabled=true;
            std::printf("MIRROR disabled present %08lx\n",static_cast<unsigned long>(status));std::fflush(stdout);
            return;
        }
        deadline=GetTickCount64()+350;
        if(!visible)SetEvent(wake);
        if(visible&&status==S_OK){
            ++shown;
            if(!reported){reported=true;report("MIRROR right");}
        }
    }
    bool active()const noexcept{return visible&&deadline>GetTickCount64()&&foreground();}
    void show(XR& x,const GameWindow& target,ID3D11Texture2D* src,
              const XrRect2Di& crop,const XrFovf& fov,float panelAspect=0.f,bool familyGameplay=false)noexcept{
        if(disabled)return;
        if(!src||!target.hwnd||GetForegroundWindow()!=target.hwnd||!target.live()||
           IsIconic(target.hwnd)||!IsWindowVisible(target.hwnd)){hide();return;}
        if(!cadence.due(Clock::now()))return;
        try{
            if(!worker){start(target);return;}
            if(target.hwnd!=game||target.pid!=pid){hide();return;}
            HWND h=window;
            if(!h)return;
            const DWORD d=dimensions;
            if(!d){SetEvent(wake);return;}
            D3D11_TEXTURE2D_DESC desc{};
            src->GetDesc(&desc);
            const UINT w=LOWORD(d),heightPx=HIWORD(d);
            mirror_detail::UV uv{};
            if(!(desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)||desc.SampleDesc.Count!=1||
               desc.ArraySize!=1||(desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&
               desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&desc.Format!=DXGI_FORMAT_R10G10B10A2_UNORM)||
               !(panelAspect>0?mirror_detail::director(desc.Width,desc.Height,uv):
                 mirror_detail::framing(desc.Width,desc.Height,crop,fov,w,heightPx,uv,familyGameplay))){
                hide();return;
            }
            if(sourceWidth!=desc.Width||sourceHeight!=desc.Height){
                clearInputs();
                sourceWidth=desc.Width;sourceHeight=desc.Height;
            }
            const auto out=mirror_detail::outputSize(w,heightPx);
            draw(x.gfx,h,src,out.w,out.h,uv,panelAspect);
        }catch(const std::exception& e){
            hide();disabled=true;
            std::printf("MIRROR disabled %s\n",e.what());std::fflush(stdout);
        }catch(...){hide();disabled=true;report("MIRROR disabled");}
    }
};
}
