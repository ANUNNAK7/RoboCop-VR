#pragma once
#include "render.hpp"

namespace host {
// Only our own text is rasterized. No display DC, window pixels or disk assets.
// The GPU holds this single image while Steam opens the selected title.
struct TitleCard {
    static constexpr int width=1024,height=336;
    HDC dc{};
    HBITMAP image{};
    HGDIOBJ previous{};
    uint32_t* bytes=nullptr;
    ~TitleCard(){
        if(previous)SelectObject(dc,previous);
        if(image)DeleteObject(image);
        if(dc)DeleteDC(dc);
    }
    void text(const wchar_t* s,int y,int size,int weight,COLORREF color){
        auto font=CreateFontW(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if(!font)fail("Font");
        auto old=SelectObject(dc,font);
        SetTextColor(dc,color);
        RECT rect{0,y,width,y+size*2};
        DrawTextW(dc,s,-1,&rect,DT_CENTER|DT_SINGLELINE|DT_NOPREFIX);
        SelectObject(dc,old);
        DeleteObject(font);
    }
    Com<ID3D11Texture2D> make(Graphics& g,bool ub){
        dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        auto& b=info.bmiHeader;
        b.biSize=sizeof(b);b.biWidth=width;b.biHeight=-height;b.biPlanes=1;b.biBitCount=32;
        void* p=nullptr;
        image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&p,nullptr,0);
        if(!dc||!image||!p)fail("Title texture");
        bytes=static_cast<uint32_t*>(p);
        previous=SelectObject(dc,image);
        std::fill_n(bytes,width*height,0xff101920u);
        for(int i=0;i<4;++i)std::fill_n(bytes+width*(64+i)+435,154,0xff78f4c3u);
        SetBkMode(dc,TRANSPARENT);
        text(L"RCVR   /   NATIVE",85,30,600,RGB(120,244,195));
        text(ub?L"Unfinished Business":L"Rogue City",129,62,600,RGB(239,248,255));
        text(L"Ожидание окна игры в Steam…",223,32,400,RGB(191,215,230));
        GdiFlush();
        for(int i=0;i<width*height;++i)bytes[i]|=0xff000000u;
        D3D11_TEXTURE2D_DESC d{};d.Width=width;d.Height=height;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{bytes,width*4};
        Com<ID3D11Texture2D> texture;
        hr(g.device->CreateTexture2D(&d,&data,texture.put()),"Title card");
        return texture;
    }
};
}
