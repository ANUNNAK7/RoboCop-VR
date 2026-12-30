// Optional visible test. Capture only the small window created in this process.
#include "../../host/selftest.hpp"
#include "../../host/marker.hpp"
using namespace host;
struct Fixture {
    HWND h{};
    void close(){if(h)DestroyWindow(h);h=nullptr;}
    ~Fixture(){close();}
};
int test(){
    SetProcessDPIAware();
    Graphics g;
    hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,g.device.put(),nullptr,g.context.put()),"hardware D3D11");
    Fixture window;
    window.h=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"RCVR WGC",
        WS_POPUP|SS_BLACKRECT,15,15,148,112,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!window.h||wgc::owner(window.h)!=GetCurrentProcessId())fail("test window");
    ShowWindow(window.h,SW_SHOWNOACTIVATE);
    UpdateWindow(window.h);
    Capture capture;Blit blit;
    if(!capture.start(window.h,g.device.p))fail(capture.error());
    for(int step=0;step<3;++step){
        int w=step==2?700:step?272:148,h=step==2?320:step?230:112;
        SetWindowPos(window.h,nullptr,0,0,w,h,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        const auto fmt=step?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        auto out=tests::texture(g,w,h,fmt);
        Surface view;view.init(g,out.p,fmt,false);
        const auto start=GetTickCount64();
        bool passed=false;
        ImageQueue pending;
        while(GetTickCount64()-start<2500){
            MSG msg{};
            while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessage(&msg);}
            if(wgc::owner(window.h)!=GetCurrentProcessId())fail("window closed");
            HDC dc=GetDC(window.h);RECT r{0,0,w,h};
            HBRUSH brush=CreateSolidBrush(RGB(31,211,74));
            FillRect(dc,&r,brush);DeleteObject(brush);
            if(step==2){
                RECT half{w/2,0,w,h};
                brush=CreateSolidBrush(RGB(31,35,224));
                FillRect(dc,&half,brush);DeleteObject(brush);
                constexpr unsigned word=0xb2d52a;
                for(int i=0;i<24;++i){
                    RECT cell{(404+i*8)*w/1000,2*h/1000,(412+i*8)*w/1000,18*h/1000};
                    FillRect(dc,&cell,(HBRUSH)GetStockObject(word&(1u<<(23-i))?WHITE_BRUSH:BLACK_BRUSH));
                }
            }
            ReleaseDC(window.h,dc);GdiFlush();
            int code=marker::missing;
            if(auto* tex=pending.newest(g,code);tex&&code==213){
                blit.copy(g,tex,out.p,view,fmt);
                auto pix=tests::read(g,out.p);
                auto left=pix[w*(h/2)+w/4],right=pix[w*(h/2)+3*w/4];
                if(((left>>8)&255)>148&&((right>>16)&255)>155){
                    report("PASS hardware WGC -> marker 213 -> GPU stereo colour split");passed=true;break;
                }
            }
            if(auto* tex=capture.poll()){
                D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
                if(d.Width==UINT(w)&&d.Height==UINT(h)&&step==2){
                    pending.push(g,tex);
                    g.context->Flush();
                }else if(d.Width==UINT(w)&&d.Height==UINT(h)){
                    blit.copy(g,tex,out.p,view,fmt);
                    auto pix=tests::read(g,out.p);
                    auto center=pix[w*(h/2)+w/2];
                    if(((center>>8)&255)>148){
                        std::printf("PASS hardware WGC %dx%d, D3D11 format %d, green channel=%u\n",w,h,int(fmt),(center>>8)&255);
                        passed=true;break;
                    }
                }
            }
            if(*capture.error())fail(capture.error());
            Sleep(10);
        }
        if(!passed)fail("no green frame in test window");
    }
    // Exercise the same shutdown order as the game viewport. The source
    // window remains live, a final frame is borrowed and a GPU copy was
    // just submitted. No readback or sleep between Flush and stop.
    for(int round=0;round<6;++round){
        if(round&&!capture.start(window.h,g.device.p))fail(capture.error());
        ImageQueue pending;
        const auto start=GetTickCount64();
        bool stopped=false;
        while(GetTickCount64()-start<2500){
            MSG msg{};
            while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessage(&msg);}
            if(wgc::owner(window.h)!=GetCurrentProcessId())fail("window closed");
            HDC dc=GetDC(window.h);RECT r{0,0,700,320};
            FillRect(dc,&r,(HBRUSH)GetStockObject(round%2?WHITE_BRUSH:BLACK_BRUSH));
            ReleaseDC(window.h,dc);GdiFlush();
            if(auto* tex=capture.poll()){
                pending.push(g,tex);
                g.context->Flush();
                capture.stop();
                capture.stop();
                if(capture.poll()||*capture.error())fail("stopped session still active");
                if(!GetModuleHandleW(L"GraphicsCapture.dll"))fail("WGC runtime unmapped during shutdown");
                stopped=true;break;
            }
            if(*capture.error())fail(capture.error());
            Sleep(8);
        }
        if(!stopped)fail("no frame for live stop test");
    }
    report("PASS six WGC stops with live window and queued GPU copies");
    if(!capture.start(window.h,g.device.p))fail(capture.error());
    window.close();
    if(capture.poll()||!*capture.error())fail("closed source");
    capture.stop();capture.stop();
    report("PASS closed window, double stop");
    return 0;
}
int main(){
    try{return test();}
    catch(const std::exception& e){std::printf("ERROR %s\n",e.what());return 1;}
}
