#pragma once
#include "common.hpp"
#include "../core/rig.hpp"
#include "../direct/marker.hpp"

namespace host {

// The readback is only one row, 0.1% of a 1000 px high surface. Keep the
// paired GPU texture until the row is readable, never wait on a mapped buffer.
struct ImageQueue {
    struct Slot {Com<ID3D11Texture2D> image,line;};
    std::array<Slot,3> slots;
    UINT width=0,height=0,front=0,count=0;
    int skipped=0;
    unsigned lastHeader=0;
    void reset(){front=count=0;}
    // WGC includes the non-client area of a framed game. Unreal paints
    // its normalized cell coordinates into the client area alone. DWM's
    // visible border is symmetric with the bottom edge (resize padding
    // is not captured). Ignore stale/window-transition sizes.
    static D3D11_BOX client(UINT w,UINT h,LONG cw,LONG ch){
        if(cw<320||ch<200||UINT(cw)>w||UINT(ch)>h||w-cw>64||h-ch>192)
            return {0,0,0,w,h,1};
        const UINT x=(w-cw)/2,y=h-ch-std::min(h-UINT(ch),x);
        return {x,y,0,x+UINT(cw),y+UINT(ch),1};
    }
    void push(Graphics& g,ID3D11Texture2D* source,HWND game=nullptr){
        D3D11_TEXTURE2D_DESC d{};source->GetDesc(&d);
        if(d.Width<320||d.Height<200||d.MipLevels!=1||d.ArraySize!=1||
           d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||d.SampleDesc.Count!=1)fail("Unexpected window texture");
        RECT area{};
        if(game)GetClientRect(game,&area);
        const auto box=client(d.Width,d.Height,area.right,area.bottom);
        d.Width=box.right-box.left;d.Height=box.bottom-box.top;
        if(width!=d.Width||height!=d.Height){
            reset();width=d.Width;height=d.Height;
            d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=0;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=0;
            auto line=d;line.Height=1;line.BindFlags=0;line.Usage=D3D11_USAGE_STAGING;line.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            for(auto& slot:slots){
                hr(g.device->CreateTexture2D(&d,nullptr,slot.image.put()),"stereo input");
                hr(g.device->CreateTexture2D(&line,nullptr,slot.line.put()),"stereo metadata");
            }
        }
        if(count==slots.size()){
            // Some drivers batch the staging copies until a swapchain is
            // released. Submit once on saturation, with no CPU-side wait.
            if((++skipped%16)==1)g.context->Flush();
            return;
        }
        auto& dst=slots[(front+count)%slots.size()];
        UINT y=box.top+marker::row(height);
        D3D11_BOX strip{box.left,y,0,box.right,y+1,1};
        g.context->CopySubresourceRegion(dst.line.p,0,0,0,0,source,0,&strip);
        g.context->CopySubresourceRegion(dst.image.p,0,0,0,0,source,0,&box);
        ++count;
    }
    // The returned texture is borrowed only until the next push().
    ID3D11Texture2D* newest(Graphics& g,int& code){
        ID3D11Texture2D* latest=nullptr;
        while(count){
            auto& current=slots[front];
            D3D11_MAPPED_SUBRESOURCE mapped{};
            auto r=g.context->Map(current.line.p,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(r==DXGI_ERROR_WAS_STILL_DRAWING)break;
            hr(r,"stereo row");
            code=marker::read(static_cast<const uint32_t*>(mapped.pData),width);
            if(code==marker::missing){
                lastHeader=0;
                for(int i=0;i<8;i++){
                    auto px=static_cast<const uint32_t*>(mapped.pData)[marker::col(width,i)];
                    lastHeader=(lastHeader<<4)|((px>>12)&15u);
                }
            }
            g.context->Unmap(current.line.p,0);
            latest=current.image.p;
            front=(front+1)%slots.size();--count;
        }
        return latest;
    }
};
struct PairInfo {
    RigCamera head{},camera[2]{};
    XrTime predicted=0;
    XrView eyes[2]{};
    CaptureUV crop[2]{};
    std::uint32_t seq=0;
};
struct ViewHistory {
    std::array<PairInfo,256> entries{};
    XrTime submitted=0;
    static constexpr XrDuration maxAge=175000000; // first pair and re-acquisition
    static constexpr XrDuration pipelineAge=215000000; // advancing pairs only
    void reset(){for(auto& p:entries)p.predicted=0;submitted=0;}
    void save(uint32_t seq,const Rig& rig,const XrView* eyes){
        auto& p=entries[seq&255];p.seq=seq;p.predicted=rig.predictedNs;
        p.head=rig.head;p.camera[0]=rig.eyes[0];p.camera[1]=rig.eyes[1];
        for(int i=0;i<2;++i){p.eyes[i]=eyes[i];p.crop[i]=rig.uv[i];}
    }
    const PairInfo* get(int code,XrTime time,bool arriving=false)const{
        if(code<0||code>255)return nullptr;
        const auto& p=entries[code];
        if(!p.predicted||p.predicted<=submitted||time<p.predicted)return nullptr;
        // A 30 Hz scene can arrive five game frames after its source pose.
        // Allow one more game tick only for a contiguous stream. Never
        // accept a stale first frame, old image, duplicate or frozen feed.
        const bool next=arriving&&submitted>0&&p.predicted-submitted<=80000000;
        if(time-p.predicted>(next?pipelineAge:maxAge))return nullptr;
        return &p;
    }
};
// Both eyes can refer to disjoint rects in one released OpenXR swapchain.
// This preserves the source's sampling density without two extra full blits.
inline XrRect2Di cropEye(int eye,UINT width,UINT height,const CaptureUV& uv){
    const int base=int((uint64_t(width)*eye)/2),limit=int((uint64_t(width)*(eye+1))/2);
    auto x=[&](double u){return std::clamp(base+int(std::lround((limit-base)*u)),base,limit);};
    auto y=[&](double v){return std::clamp(int(std::lround(height*v)),0,int(height));};
    int left=x(uv.u0),top=y(uv.v0);
    return {{left,top},{x(uv.u1)-left,y(uv.v1)-top}};
}
}
