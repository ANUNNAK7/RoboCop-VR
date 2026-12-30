#pragma once
#include "prepare.hpp"
#include "amd/amd_fi.hpp"
#include "nvidia/dlssg.hpp"
#include <cstring>

namespace rcvr::fg {
// Staging consumes only validated PRIVATE copies, never the transient engine
// descriptors seen by ViewTrace. Source state stays unchanged. One dedicated
// DIRECT list and a single in-flight frame per instance, on the host device.
struct Stamp {
    uint64_t generation{},source{};
    bool matches(Stamp b)const{return source&&generation&&generation==b.generation&&source==b.source;}
};
struct Atlas {
    amd::Texture color{},depth{},velocity{};
    Stamp stamps[3]{}; // actual tags for color / depth / motion
    Params regions[2]{};
    nvidia::Camera cameras[2]{};
    Stamp cameraStamp[2]{};
    float deltaMs{},unitsToMeters{};
    bool cut{},verifiedMotion{},hudless{};
};
struct Stage {
    using Texture=amd::Texture;
    template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
private:
    Ref<ID3D12Device> device_;
    Ref<ID3D12DescriptorHeap> heap;
    Ref<ID3D12Resource> resources[2][4];
    Texture images[2][4]{};
    UINT step{};
    amd::Config cfg{};
    Prepare prep;
    Stamp previous{};
    uint64_t busyUntil{};
    bool reset=true,initialized=false;
    static constexpr auto read=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    static constexpr auto write=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    static constexpr auto copy=D3D12_RESOURCE_STATE_COPY_DEST;
    bool valid(const Atlas& a)const{
        auto& c=a.color.desc;auto& z=a.depth.desc;auto& v=a.velocity.desc;
        if(!a.hudless||!a.verifiedMotion||!a.stamps[0].matches(a.stamps[1])||
           !a.stamps[0].matches(a.stamps[2])||a.deltaMs<=0||a.deltaMs>100||
           !std::isfinite(a.deltaMs)||!std::isfinite(a.unitsToMeters)||a.unitsToMeters<=0||
           c.Width!=cfg.display.width*2||c.Height!=cfg.display.height||
           c.Format!=cfg.colorFormat||a.color.state!=D3D12_RESOURCE_STATE_COPY_SOURCE||
           z.Width!=v.Width||z.Height!=v.Height||z.Width>16384||
           z.Format!=DXGI_FORMAT_R32_FLOAT||a.depth.state!=read||a.velocity.state!=read||
           (v.Format!=DXGI_FORMAT_R16G16_FLOAT&&v.Format!=DXGI_FORMAT_R32G32_FLOAT&&
            v.Format!=DXGI_FORMAT_R16G16_UNORM&&v.Format!=DXGI_FORMAT_R16G16B16A16_UNORM))return false;
        for(auto* t:{&a.color,&a.depth,&a.velocity}){
            auto& desc=t->desc;
            if(!t->resource||t->device!=device_.Get()||desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||
                desc.MipLevels!=1||desc.DepthOrArraySize!=1||desc.SampleDesc.Count!=1||
                (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))return false;
            for(auto& set:images)for(auto& i:set)if(i.resource==t->resource)return false;
        }
        if(a.color.resource==a.depth.resource||a.color.resource==a.velocity.resource||
           a.velocity.resource==a.depth.resource)return false;
        for(unsigned i=0;i<2;++i){
            auto& p=a.regions[i];auto& cam=a.cameras[i];
            if(!a.stamps[0].matches(a.cameraStamp[i])||
               p.width!=cfg.render.width||p.height!=cfg.render.height||
               !p.valid(unsigned(z.Width),z.Height)||
               !(cam.nearPlane>0&&cam.farPlane>cam.nearPlane&&std::isfinite(cam.farPlane)&&
                 cam.fovRadians>0&&cam.fovRadians<3.141593f&&std::abs(cam.jitter[0])<=1&&std::abs(cam.jitter[1])<=1)||
               (p.encoding==Encoding::sparseZero&&std::memcmp(p.clipToPrevious,cam.clipToPrevious,sizeof(p.clipToPrevious))))return false;
        }
        return true;
    }
    void transition(ID3D12GraphicsCommandList* cmd,bool before){
        D3D12_RESOURCE_BARRIER barriers[6]{};
        unsigned n=0;
        for(auto& set:images)for(unsigned j=0;j<3;++j){
            auto state=j?write:copy;
            barriers[n++].Transition={set[j].resource,0,before?read:state,before?state:read};
        }
        cmd->ResourceBarrier(n,barriers);
    }
public:
    Stage()=default;
    Stage(const Stage&)=delete;
    Stage& operator=(const Stage&)=delete;
    HRESULT init(ID3D12Device* d,const amd::Config& config){
        if(!d||device_||config.motionIncludesJitter||config.render.width<64||config.render.height<64||
           config.display.width<config.render.width||config.display.height<config.render.height||
           config.display.width>8192||config.display.height>16384||
           (config.colorFormat!=DXGI_FORMAT_R8G8B8A8_UNORM&&
            config.colorFormat!=DXGI_FORMAT_R10G10B10A2_UNORM))return E_INVALIDARG;
        device_=d;cfg=config;
        auto hr=prep.init(d);
        if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,8,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        hr=d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap));
        if(FAILED(hr))return hr;
        step=d->GetDescriptorHandleIncrementSize(hd.Type);
        D3D12_HEAP_PROPERTIES props{};
        props.Type=D3D12_HEAP_TYPE_DEFAULT;props.CreationNodeMask=props.VisibleNodeMask=1;
        const DXGI_FORMAT fmt[]={cfg.colorFormat,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,cfg.colorFormat};
        for(unsigned eye=0;eye<2;++eye){
            auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
            cpu.ptr+=(4*eye+2)*step;
            for(unsigned k=0;k<4;++k){
                auto size=k==1||k==2?cfg.render:cfg.display;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width=size.width;desc.Height=size.height;desc.Format=fmt[k];
                desc.SampleDesc.Count=desc.MipLevels=desc.DepthOrArraySize=1;
                if(k)desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                const auto initial=k==3?write:read;
                auto& res=resources[eye][k];
                hr=d->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,initial,nullptr,IID_PPV_ARGS(&res));
                if(FAILED(hr))return hr;
                images[eye][k]={res.Get(),d,desc,initial};
                if(k==1||k==2){
                    d->CreateUnorderedAccessView(res.Get(),nullptr,nullptr,cpu);
                    cpu.ptr+=step;
                }
            }
        }
        initialized=true;
        return S_OK;
    }
    // A caller discarding this list before submission must also retire this
    // Stage and the SDK contexts, never advance their fence on a failed job.
    HRESULT record(const Atlas& a,const amd::List& list,uint64_t done,uint64_t signal,
                   amd::Pair& output){
        output={};
        if(!initialized||!list.commands||list.device!=device_.Get()||done==UINT64_MAX||
           signal==UINT64_MAX||signal<=done||done<busyUntil)return E_PENDING;
        auto stamp=a.stamps[0];
        if(!valid(a)||(previous.generation&&previous.generation!=stamp.generation)||
           previous.source>=stamp.source){reset=true;return E_INVALIDARG;}
        auto* cmd=list.commands;
        for(unsigned i=0;i<2;++i){
            auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
            cpu.ptr+=4*i*step;
            device_->CreateShaderResourceView(a.depth.resource,nullptr,cpu);
            cpu.ptr+=step;
            device_->CreateShaderResourceView(a.velocity.resource,nullptr,cpu);
        }
        transition(cmd,true);
        auto hr=prep.record(cmd,heap.Get(),step,unsigned(a.depth.desc.Width),a.depth.desc.Height,a.regions);
        if(FAILED(hr)){reset=true;return hr;}
        output.list=list;output.deltaMs=a.deltaMs;
        for(unsigned i=0;i<2;++i){
            auto& e=output.eyes[i];auto& set=images[i];auto& cam=a.cameras[i];
            e.frame=stamp.source;e.cut=reset||a.cut||stamp.source!=previous.source+1;
            e.color=set[0];e.depth=set[1];e.motion=set[2];e.output=set[3];
            e.jitterPx={cam.jitter[0],cam.jitter[1]};e.motionScale={1,1};
            e.nearPlane=cam.nearPlane;e.farPlane=cam.farPlane;e.fovYRadians=cam.fovRadians;
            e.unitsToMeters=a.unitsToMeters;
            D3D12_TEXTURE_COPY_LOCATION src{},dst{};
            src.pResource=a.color.resource;dst.pResource=e.color.resource;
            auto w=cfg.display.width;
            D3D12_BOX box{i*w,0,0,(i+1)*w,cfg.display.height,1};
            cmd->CopyTextureRegion(&dst,0,0,0,&src,&box);
        }
        transition(cmd,false);
        busyUntil=signal;previous=stamp;reset=false;
        return S_OK;
    }
    // Only the two disable buffers are vendor-specific. They must be read back
    // after completion and checked through nvidia::ApiV1::acceptCompleted.
    static nvidia::Pair asNvidia(const amd::Pair& p,const Atlas& a,
                                const nvidia::Output (&flags)[2]){
        nvidia::Pair out{};
        for(unsigned i=0;i<2;++i){
            auto& s=p.eyes[i];auto& e=out.eyes[i];
            if(!s.frame||s.frame!=a.stamps[0].source||!a.stamps[0].matches(a.cameraStamp[i]))return {};
            e.frame=s.frame;e.index=i;e.cut=s.cut;e.camera=a.cameras[i];
            e.color={s.color.resource,0,0,s.color.state};
            e.motion={s.motion.resource,0,0,s.motion.state};
            e.depth={s.depth.resource,0,0,s.depth.state};
            e.interpolated={s.output.resource,s.output.state};
            e.disable=flags[i];
        }
        return out;
    }
};
}
