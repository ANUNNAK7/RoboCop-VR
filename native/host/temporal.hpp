#pragma once
#include "common.hpp"

namespace host {

// One byte per pixel per image. Keep luminance, never previous RGB,
// positions or an XR swapchain reference. Both eyes use the same ping-pong
// index and history never samples a neighbouring pixel.
struct LumaHistory {
    struct Plane {
        Com<ID3D11ShaderResourceView> input;
        Com<ID3D11RenderTargetView> output;
    } planes[2];
    static constexpr uint64_t maxPixels=18u*1024u*1024u;
    UINT width=0,height=0,index=0;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    D3D11_VIEWPORT crop{};
    bool valid=false;
    void release(){
        planes[0]=Plane{};planes[1]=Plane{};
        valid=false;index=0;width=height=0;format=DXGI_FORMAT_UNKNOWN;
    }
    bool allocate(Graphics& g,UINT w,UINT h){
        if(!w||!h||uint64_t(w)*h>maxPixels)return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8_UNORM;
        d.Usage=D3D11_USAGE_DEFAULT;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        Plane p[2];
        for(auto& slot:p){
            Com<ID3D11Texture2D> t;
            if(FAILED(g.device->CreateTexture2D(&d,nullptr,t.put()))||
               FAILED(g.device->CreateShaderResourceView(t.p,nullptr,slot.input.put()))||
               FAILED(g.device->CreateRenderTargetView(t.p,nullptr,slot.output.put())))return false;
        }
        planes[0]=std::move(p[0]);planes[1]=std::move(p[1]);
        return true;
    }
    bool prepare(Graphics& g,const D3D11_TEXTURE2D_DESC& d,const D3D11_VIEWPORT& vp){
        if(d.Width!=width||d.Height!=height||d.Format!=format){
            release();
            width=d.Width;height=d.Height;format=d.Format;
            if(!allocate(g,width,height)){
                // Cache the failed dimensions. Never retry every frame in a
                // memory-limited session or interrupt the regular spatial pass.
                report("HISTORY spatial fallback");
                return false;
            }
            std::printf("HISTORY R8 %ux%u bytes=%llu\n",width,height,2ull*width*height);
        }
        if(!planes[0].input)return false;
        if(vp.TopLeftX!=crop.TopLeftX||vp.TopLeftY!=crop.TopLeftY||
           vp.Width!=crop.Width||vp.Height!=crop.Height)valid=false;
        crop=vp;
        return true;
    }
    ID3D11RenderTargetView* next()const{return planes[index^1u].output.p;}
    ID3D11ShaderResourceView* previous()const{return valid?planes[index].input.p:nullptr;}
    void commit(){index^=1u;valid=true;}
};
}
