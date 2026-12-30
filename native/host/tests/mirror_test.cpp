// CPU geometry + software D3D11, no real game, physical GPU or window.
#define RCVR_TEST_MIRROR
#include "../selftest.hpp"
#include "../mirror.hpp"
#include "../family_optics.hpp"
#define EXPECT(c) do{if(!(c)){std::fprintf(stderr,"FAIL mirror line %d\n",__LINE__);return 1;}}while(false)

namespace host {
struct MirrorFixture {
    static void run(){
        using namespace host::tests;
        using namespace host::mirror_detail;
        Graphics g;
        g.create(nullptr); // WARP only
        Mirror m;
        m.prepareFamily(g);
        expect(!m.disabled&&m.deferred,"family mirror preparation");
        constexpr unsigned w=640,h=360,dw=320,dh=180,guard=10;
        const auto output=texture(g,dw,dh,DXGI_FORMAT_B8G8R8A8_UNORM);
        hr(g.device->CreateRenderTargetView(output.p,nullptr,m.color.put()),"mirror test output");
        XrRect2Di eyes[2]={{{0,guard},{w/2,h-guard}},{{w/2,guard},{w/2,h-guard}}};
        for(auto format:{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM}){
            const uint32_t green=format==DXGI_FORMAT_R10G10B10A2_UNORM?0xc00ffc00u:0xff00ff00u;
            Pixels source(w*h,0xffffffffu);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.Format=format;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            Com<ID3D11Texture2D> input;
            hr(g.device->CreateTexture2D(&desc,nullptr,input.put()),"mirror test input");
            m.sourceWidth=w;m.sourceHeight=h;
            for(auto game:{FamilyOptics::Model::rogueCity,FamilyOptics::Model::unfinishedBusiness}){
                for(unsigned y=0;y<h;++y)
                    std::fill_n(&source[y*w+w/2],w/2,y<guard?0xffffffffu:green);
                g.context->UpdateSubresource(input.p,0,nullptr,source.data(),4*w,0);
                PairInfo info;
                expect(FamilyOptics::crop(game,info,w,h,eyes),"family geometry");
                UV uv{};
                expect(framing(w,h,eyes[1],info.eyes[1].fov,dw,dh,uv),"family UV");
                m.render(g,input.p,dw,dh,uv,0);
                auto rgb=read(g,output.p);
                for(auto p:rgb)expect(p==0xff00ff00u,"wrong eye, black frame or leaked marker");
                // Simulate the expanded desktop reticle during fire (~33/1250)
                // extending into the right eye. Direct must not crop it out.
                for(unsigned y=0;y<h;++y)std::fill_n(&source[y*w+w/2],9,0xffffffffu);
                g.context->UpdateSubresource(input.p,0,nullptr,source.data(),4*w,0);
                m.render(g,input.p,dw,dh,uv,0);
                expect(read(g,output.p)[dh/2*dw]==0xffffffffu,"unexpected Direct trim");
                const UV before=uv;
                expect(framing(w,h,eyes[1],info.eyes[1].fov,dw,dh,uv,true),"family seam geometry");
                expect(std::abs(uv.w/before.w-.968f)<.00001f&&std::abs(uv.h/before.h-.968f)<.00001f&&
                    std::abs((uv.x+uv.w)-(before.x+before.w))<.00001f,"seam aspect or outer edge");
                m.render(g,input.p,dw,dh,uv,0);
                for(auto p:read(g,output.p))expect(p==0xff00ff00u,"leaked Family desktop reticle");
                for(unsigned y=0;y<h;++y)std::fill_n(&source[y*w+w/2],w/2,green);
                g.context->UpdateSubresource(input.p,0,nullptr,source.data(),4*w,0);
                const float aspect=game==FamilyOptics::Model::rogueCity?4.f/3.f:float(w/2)/h;
                expect(director(w,h,uv),"family director geometry");
                m.render(g,input.p,dw,dh,uv,aspect);
                rgb=read(g,output.p);
                const int bar=game==FamilyOptics::Model::rogueCity?40:80;
                for(int y=0;y<int(dh);++y)for(int x=0;x<int(dw);++x){
                    const bool film=x>=bar&&x<int(dw)-bar;
                    expect(rgb[y*dw+x]==(film?0xff00ff00u:0xff000000u),"cinema framing");
                }
            }
            m.pending=true;
            m.hide();
            expect(!m.pending&&!m.inputs[0].source&&!m.inputs[0].view,"cancel queued mirror and release source");
        }
    }
};
}

int main(){
    using namespace host::mirror_detail;
    for(auto invalid:{L"0",L"1",L"72x",L"90",L"",L"6 ",L"01"}){
        SetEnvironmentVariableW(L"RCVR_MIRROR_HZ",invalid);
        EXPECT(Cadence::preference()==30);
    }
    for(unsigned rate:{30u,36u,60u,72u}){
        SetEnvironmentVariableW(L"RCVR_MIRROR_HZ",std::to_wstring(rate).c_str());
        Cadence schedule;
        EXPECT(schedule.hz==rate);
        unsigned draws=0;
        for(int i=0;i<720;++i)
            draws+=schedule.due(host::Clock::time_point{}+std::chrono::nanoseconds(i*1000000000LL/72));
        EXPECT(draws==10*rate);
    }
    SetEnvironmentVariableW(L"RCVR_MIRROR_HZ",nullptr);
    SetEnvironmentVariableW(L"RCVR_FAMILY_MIRROR",nullptr);
    EXPECT(familyEnabled());
    SetEnvironmentVariableW(L"RCVR_FAMILY_MIRROR",L"0");
    EXPECT(!familyEnabled());
    SetEnvironmentVariableW(L"RCVR_FAMILY_MIRROR",L"1");
    EXPECT(familyEnabled());
    for(auto display:{Size{3840,2160},Size{2240,1290},Size{3440,1440},Size{1200,1600},
                      Size{1920,1080},Size{1280,720},Size{853,479},Size{320,200}}){
        const auto out=outputSize(display.w,display.h);
        EXPECT(out.w>0&&out.h>0&&out.w<=1280&&out.h<=720);
        EXPECT(out.w<=display.w&&out.h<=display.h);
        if(display.w<=1280&&display.h<=720)EXPECT(out.w==display.w&&out.h==display.h);
        else EXPECT(out.w==1280||out.h==720);
        EXPECT(std::abs(double(out.w)*display.h-double(out.h)*display.w)<=.5*std::max(display.w,display.h));
    }
    EXPECT(!outputSize(0,800).h&&!outputSize(450,0).w);
    EXPECT(outputSize(3840,2160).w==1280&&outputSize(3840,2160).h==720);
    EXPECT(outputSize(2240,1290).w==1250&&outputSize(2240,1290).h==720);
    const auto start=host::Clock::time_point{}+std::chrono::seconds(1);
    for(int rate:{18,27,30,36,38,45,60,72,90,120}){
        Cadence cadence;
        int draws=0;
        for(int i=0;i<rate*5;++i){
            const auto time=start+std::chrono::nanoseconds(i*1000000000LL/rate);
            draws+=cadence.due(time);
            EXPECT(!cadence.due(time));
        }
        EXPECT(draws==5*std::min(rate,30));
        const auto resume=start+std::chrono::seconds(7);
        EXPECT(cadence.due(resume));
        EXPECT(!cadence.due(resume+std::chrono::milliseconds(15)));
        EXPECT(cadence.due(resume+std::chrono::milliseconds(34)));
        cadence={};
        EXPECT(cadence.due(resume+std::chrono::milliseconds(35)));
    }
    constexpr XrRect2Di crop{{2050,54},{2012,1840}};
    constexpr XrFovf fov{-.73f,.85f,.81f,-.79f};
    UV uv{};
    for(auto display:{SIZE{1920,1080},SIZE{3440,1440},SIZE{1200,1600}}){
        const auto w=display.cx,h=display.cy;
        EXPECT(framing(4096,2048,crop,fov,w,h,uv));
        EXPECT(uv.x*4096>=2050.49&&uv.y*2048>=54.49);
        EXPECT((uv.x+uv.w)*4096<=4061.51&&(uv.y+uv.h)*2048<=1893.51);
        const double fw=uv.w*4096/2011.,fh=uv.h*2048/1839.;
        const double dx=std::tan(fov.angleRight)-std::tan(fov.angleLeft);
        const double dy=std::tan(fov.angleUp)-std::tan(fov.angleDown);
        EXPECT(std::abs(fw*dx/(fh*dy)-double(w)/h)<.00001);
        EXPECT(std::abs(std::max(fw,fh)-1.)<.00001);
        if(w>h)EXPECT((uv.y*2048-54.5)/1839.+fh*.5>std::tan(fov.angleUp)/dy);
    }
    EXPECT(!framing(4096,2048,crop,fov,1920,0,uv));
    EXPECT(!framing(3840,2048,crop,fov,1920,1080,uv));
    EXPECT(!framing(4096,2048,crop,{},1920,1080,uv));
    EXPECT(!director(4095,2048,uv)&&!director(0,0,uv)&&!director(64,1,uv));
    EXPECT(director(4224,2376,uv));
    EXPECT(uv.x>.5f&&uv.x+uv.w<1.f&&uv.y>0&&uv.y+uv.h<1.f);
    const auto portrait=viewport(400,720,4.f/3.f);
    EXPECT(portrait.Height==300.f&&portrait.TopLeftY==210.f);
    std::puts("PASS right-eye framing, FOV, hand bias, border guard, 720p cap and 30 fps pacing");
    try {host::MirrorFixture::run();}
    catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}
    std::puts("PASS WARP family monitor: both games, RGB10, RGBA, BGRA, right eye, guard, reticle seam, cinema, cancellation");
}
