#pragma once
#include <d3d11_4.h>
#include <type_traits>
#include "stage.hpp"

namespace rcvr::fg {
// One complete stereo image per slot, not one publication per eye. Host-owned
// resources. No name, cross-process handles, engine address or system hooks.
// Serialized use on the render thread; retire only after both fences complete.
class PublishedPair {
    template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
    Ref<ID3D12Device> device;
    Ref<ID3D12Resource> target;
    Ref<ID3D11Texture2D> texture;
    Ref<ID3D12Fence> produced,consumed;
    Ref<ID3D11Fence> arrived,returned;
    Ref<ID3D11DeviceContext4> context;
    unsigned w{},h{};
    DXGI_FORMAT fmt{};
    uint64_t ordinal{};
    Stamp stamp{};
    enum class State { closed, available, recorded, submitted, reading, failed };
    State state{State::closed};
    template<class A,class B>
    HRESULT share(A* resource,ID3D11Device5* recipient,Ref<B>& result){
        HANDLE handle{};
        auto hr=device->CreateSharedHandle(resource,nullptr,GENERIC_ALL,nullptr,&handle);
        if(FAILED(hr))return hr;
        if constexpr(std::is_same_v<B,ID3D11Fence>)
            hr=recipient->OpenSharedFence(handle,IID_PPV_ARGS(result.GetAddressOf()));
        else hr=recipient->OpenSharedResource1(handle,IID_PPV_ARGS(result.GetAddressOf()));
        CloseHandle(handle);
        return hr;
    }
public:
    PublishedPair()=default;
    PublishedPair(const PublishedPair&)=delete;
    PublishedPair& operator=(const PublishedPair&)=delete;
    HRESULT init(ID3D12Device* d,ID3D11Device5* receiver,const amd::Config& cfg){
        if(!d||!receiver||device||!cfg.display.width||!cfg.display.height||
           cfg.display.width>8192||cfg.display.height>16384||
           (cfg.colorFormat!=DXGI_FORMAT_R8G8B8A8_UNORM&&cfg.colorFormat!=DXGI_FORMAT_R10G10B10A2_UNORM))
            return E_INVALIDARG;
        device=d;w=cfg.display.width;h=cfg.display.height;fmt=cfg.colorFormat;
        receiver->GetImmediateContext3(&context3);
        if(!context3)return E_NOINTERFACE;
        auto hr=context3.As(&context);
        if(FAILED(hr))return hr;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=w*2;desc.Height=h;
        desc.Format=fmt;desc.MipLevels=desc.DepthOrArraySize=desc.SampleDesc.Count=1;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        hr=d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,D3D12_RESOURCE_STATE_COMMON,
            nullptr,IID_PPV_ARGS(&target));
        if(FAILED(hr))return hr;
        hr=share(target.Get(),receiver,texture);
        if(FAILED(hr))return hr;
        hr=d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&produced));
        if(FAILED(hr))return hr;
        hr=d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&consumed));
        if(FAILED(hr))return hr;
        hr=share(produced.Get(),receiver,arrived);
        if(FAILED(hr))return hr;
        hr=share(consumed.Get(),receiver,returned);
        if(SUCCEEDED(hr))state=State::available;
        return hr;
    }
    bool reusable()const{
        return state==State::available&&consumed->GetCompletedValue()==ordinal&&
            produced->GetCompletedValue()==ordinal&&ordinal<UINT64_MAX-1;
    }
    // Both output surfaces came from a single Stage and are back in UAV.
    HRESULT record(Stamp tag,const amd::Pair& p){
        if(!reusable())return E_PENDING;
        auto* cmd=p.list.commands;
        if(!cmd||device.Get()!=p.list.device||!tag.source||!tag.generation||
           (stamp.generation==tag.generation&&stamp.source>=tag.source)||
           p.eyes[0].output.resource==p.eyes[1].output.resource)return E_INVALIDARG;
        D3D12_RESOURCE_BARRIER b[3]{};
        b[0].Transition={target.Get(),0,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST};
        for(unsigned i=0;i<2;++i){
            auto& out=p.eyes[i].output;
            if(p.eyes[i].cut||p.eyes[i].frame!=tag.source||!out.resource||
               out.device!=device.Get()||out.state!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS||
               out.desc.Width!=w||out.desc.Height!=h||out.desc.Format!=fmt)return E_INVALIDARG;
            b[i+1].Transition={out.resource,0,out.state,D3D12_RESOURCE_STATE_COPY_SOURCE};
        }
        cmd->ResourceBarrier(3,b);
        for(unsigned i=0;i<2;++i){
            D3D12_TEXTURE_COPY_LOCATION src{},dst{};
            src.pResource=p.eyes[i].output.resource;dst.pResource=target.Get();
            cmd->CopyTextureRegion(&dst,i*w,0,0,&src,nullptr);
        }
        for(auto& barrier:b)std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        cmd->ResourceBarrier(3,b);
        stamp=tag;
        state=State::recorded;
        return S_OK;
    }
    HRESULT submitted(ID3D12CommandQueue* queue){
        if(state!=State::recorded||!queue)return E_INVALIDARG;
        auto hr=queue->Signal(produced.Get(),++ordinal);
        state=SUCCEEDED(hr)?State::submitted:State::failed;
        return hr;
    }
    // Must also pass the result from AMD ready() or NGX acceptCompleted(), covering
    // both disable flags, BEFORE acquire. Poll, never stall the OpenXR loop.
    ID3D11Texture2D* acquire(Stamp expected,bool vendorReady){
        if(state!=State::submitted||!stamp.matches(expected)||!vendorReady||
           arrived->GetCompletedValue()!=ordinal)return nullptr;
        if(FAILED(context->Wait(arrived.Get(),ordinal))){state=State::failed;return nullptr;}
        state=State::reading;
        return texture.Get();
    }
    HRESULT finish(){
        if(state!=State::reading)return E_INVALIDARG;
        auto hr=context->Signal(returned.Get(),ordinal);
        state=SUCCEEDED(hr)?State::available:State::failed;
        context->Flush();
        return hr;
    }
    // Drop a rejected, late or superseded pair after GPU completion.
    HRESULT discard(){
        if(state!=State::submitted||arrived->GetCompletedValue()!=ordinal)return E_PENDING;
        state=State::reading;
        return finish();
    }
private:
    Ref<ID3D11DeviceContext3> context3;
};
}
