#pragma once
#include "room.hpp"
#include "theater.hpp"
#include "tests/haptics_test.hpp"

namespace host::tests {
inline void expect(bool ok,const char* why){if(!ok)fail(why);}
using Pixels=std::vector<uint32_t>;
inline Com<ID3D11Texture2D> texture(Graphics& g,UINT w,UINT h,DXGI_FORMAT fmt,const Pixels* fill=nullptr){
    D3D11_TEXTURE2D_DESC d{};
    d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=fmt;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    D3D11_SUBRESOURCE_DATA data{fill?fill->data():nullptr,w*4};
    Com<ID3D11Texture2D> t;
    hr(g.device->CreateTexture2D(&d,fill?&data:nullptr,t.put()),"test texture");
    return t;
}
inline Pixels read(Graphics& g,ID3D11Texture2D* tex){
    g.context->OMSetRenderTargets(0,nullptr,nullptr);
    D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Com<ID3D11Texture2D> stage;
    hr(g.device->CreateTexture2D(&d,nullptr,stage.put()),"test staging");
    g.context->CopyResource(stage.p,tex);
    Pixels p(d.Width*d.Height);
    D3D11_MAPPED_SUBRESOURCE m{};
    hr(g.context->Map(stage.p,0,D3D11_MAP_READ,0,&m),"test read");
    for(UINT y=0;y<d.Height;++y)
        std::memcpy(&p[y*d.Width],static_cast<const char*>(m.pData)+m.RowPitch*y,4*d.Width);
    g.context->Unmap(stage.p,0);
    return p;
}
inline void bmp(const wchar_t* file,const Pixels& data,UINT w,UINT h){
    BITMAPFILEHEADER f{};BITMAPINFOHEADER b{};
    f.bfType=0x4d42;f.bfOffBits=sizeof(f)+sizeof(b);f.bfSize=f.bfOffBits+w*h*4;
    b.biSize=sizeof(b);b.biWidth=LONG(w);b.biHeight=-LONG(h);b.biPlanes=1;b.biBitCount=32;
    auto fp=_wfopen(file,L"wb");
    if(!fp)fail("Cannot open test image");
    bool ok=std::fwrite(&f,sizeof(f),1,fp)&&std::fwrite(&b,sizeof(b),1,fp)&&
        std::fwrite(data.data(),4,w*h,fp)==w*h;
    if(std::fclose(fp)||!ok)fail("Cannot save test image");
}
inline void run(const wchar_t* preview){
    hapticsTest();
    Calibration wrist;
    expect(wrist.pitchDeg==-40 && wrist.rollDeg==0,"default wrist");
    for(int angle=-60;angle<=-20;angle+=5)
        expect(wristOption(L"wrist="+std::to_wstring(angle),wrist)&&wrist.pitchDeg==angle&&wrist.rollDeg==0,"wrist option");
    expect(!wristOption(L"wrist=-35x",wrist)&&!wristOption(L"wrist=-15",wrist)
        &&!wristOption(L"lite",wrist)&&wrist.pitchDeg==-20,"reject invalid wrist");
    expect(gameFile(L"rc",L"D:\\Steam\\RoboCop\\Game\\Binaries\\Win64\\RoboCop-Win64-Shipping.exe"),"RC window");
    expect(gameFile(L"ub",L"E:\\RoboCop UB\\Game\\Binaries\\Win64\\RoboCopUnfinishedBusiness-Win64-Shipping.exe"),"UB window");
    expect(!gameFile(L"ub",L"D:\\Steam\\RoboCop\\Game\\Binaries\\Win64\\RoboCop-Win64-Shipping.exe"),"cross launch");
    expect(!gameFile(L"rc",L"D:\\Steam\\RoboCop.exe"),"wrong executable");
    Graphics g;g.create(nullptr);
    {
        TitleCard card;
        auto load=card.make(g,true);
        auto pixels=read(g,load.p);
        expect(std::count_if(pixels.begin(),pixels.end(),[](uint32_t p){return (p&255)>192;})>2000,"title card");
    }
    Room room;
    room.init(g);
    XR::Input input;
    Sample head{{},true};
    input.raw[0]={toXR({{46,-23,-17},detail::spin(Y,detail::radians(-34))}),true};
    input.raw[1]={toXR({{47,23,-15},detail::spin(Y,detail::radians(-40))}),true};
    input.aim[1]={toXR({{40,0,4},{}}),true};
    input.squeeze[0]=.88f;input.squeeze[1]=.39f;input.trigger[1]=.9f;
    input.frame=track(head,input.raw[0],input.raw[1]);
    Anchor anchor;anchor.update(input,100,false);
    auto panel=anchor.panel();
    expect(anchor.valid&&panel.position.z<-2.39f,"panel placement");
    room.update(g,input,anchor.center,1./90);
    expect(!room.lab.hits,"ignore held trigger on entry");
    input.trigger[1]=0;
    room.update(g,input,anchor.center,1./90);
    input.trigger[1]=.9f;
    for(int i=0;i<4;++i)room.update(g,input,anchor.center,1./90);
    expect(room.lab.hits==1&&room.lab.last[0].valid&&room.lab.last[1].valid,"grip, hands, one trigger");
    const UINT w=1120,h=680;
    const auto fmt=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    auto tex=texture(g,w,h,fmt);
    Surface target;target.init(g,tex.p,fmt,true);
    const Pose gaze{{},detail::spin(Y,.145)};
    EyeSample views[2];
    for(int i=0;i<2;++i)
        views[i]={{toXR({Y*(i?3.2:-3.2),gaze.q}),true},{-.71,.71,.48,-.48},99};
    auto pair=projectPair(99,gaze,views,anchor.center,{});
    expect(pair.valid,"eye pair");
    auto render=[&](int side){
        room.eye(g,target,pair.eyes[side],pair.optics[side]);
        return read(g,tex.p);
    };
    Pixels left=render(0),right=render(1);
    UINT diff=0,lit=0;
    for(size_t i=0;i<left.size();++i){
        if(left[i]!=right[i])++diff;
        if(((left[i]>>8)&255)>170)++lit;
    }
    expect(diff>w*h/50&&lit>800,"invalid stereo");
    if(preview)bmp(preview,left,w,h);
    std::printf("PASS WARP stereo %ux%u different=%u lit=%u vertices=%zu+%zu\n",
                w,h,diff,lit,room.lab.scene.v.size(),room.lab.body.v.size());
    input.squeeze[0]=input.squeeze[1]=1;
    input.frame.head.pose.p.y=21;
    anchor.update(input,200,false);
    anchor.update(input,800000201,false);
    expect(anchor.center.p.y==21,"recentering");
    input.frame.head.pose.p.y=40;anchor.update(input,1700000201,false);
    expect(anchor.center.p.y==21,"one recenter");
    Blit blit;
    for(UINT size:{32u,61u}){
        Pixels fill(size*16);
        for(UINT i=0;i<fill.size();++i)fill[i]=0xff000000|(i*971321u&0xffffff);
        auto src=texture(g,size,16,DXGI_FORMAT_B8G8R8A8_UNORM,&fill);
        for(auto f:{fmt,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM}){
            auto dst=texture(g,size,16,f);
            Surface surface;surface.init(g,dst.p,f,false);
            blit.copy(g,src.p,dst.p,surface,f);
            auto copy=read(g,dst.p);
            for(size_t i=0;i<fill.size();++i)for(int c=0;c<3;++c){
                auto a=(fill[i]>>(c*8))&255;
                auto b=(copy[i]>>((f==fmt?c:2-c)*8))&255;
                double x=a/255.;
                double expected=f==DXGI_FORMAT_R8G8B8A8_UNORM?
                    255*(x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4)):a;
                expect(std::abs(expected-b)<1.2,"capture color or channel mismatch");
            }
        }
    }
    report("PASS screen resize, sRGB GPU copy, RGBA conversion, recenter, window routing");
}
}
