// Standalone software-only check. Requires d3d12, d3dcompiler_47, dxgi and dxguid.
// Explicit WARP selection, with no default device or hardware fallback.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_4.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../eye_composite.hpp"
#include "../marker.hpp"
template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
#define CHECK(x) do{auto result=(x);if(FAILED(result)){printf("E %d %lx\n",__LINE__,(unsigned long)result);return 1;}}while(false)
int run(DXGI_FORMAT format,bool dark,bool shaderInput,std::vector<unsigned>& reference){
    Ref<IDXGIFactory4> factory;
    CHECK(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())));
    Ref<IDXGIAdapter1> warp;
    CHECK(factory->EnumWarpAdapter(IID_PPV_ARGS(warp.GetAddressOf())));
    DXGI_ADAPTER_DESC1 desc{};
    CHECK(warp->GetDesc1(&desc));
    if(!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)||desc.VendorId!=0x1414)return 2;
    Ref<ID3D12Device> d;
    CHECK(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(d.GetAddressOf())));
    Ref<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC cq{};
    CHECK(d->CreateCommandQueue(&cq,IID_PPV_ARGS(queue.GetAddressOf())));
    Ref<ID3D12CommandAllocator> alloc;
    CHECK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(alloc.GetAddressOf())));
    Ref<ID3D12GraphicsCommandList> list;
    CHECK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(list.GetAddressOf())));
    Ref<ID3D12Fence> fence;
    CHECK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(fence.GetAddressOf())));
    HANDLE ev=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!ev)return 3;
    constexpr UINT W=1024,H=512;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=800;tex.Height=450;
    tex.Format=format;
    tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
    tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    rcvr::direct::EyeComposite comp;
    CHECK(comp.init(d.Get(),tex,W,H,shaderInput));
    if(comp.samplesBack()!=shaderInput)return 16;
    Ref<ID3D12Resource> other,wrongSize,wrongFormat;
    const auto fresh=[&](Ref<ID3D12Resource>& out,D3D12_RESOURCE_DESC desc){
        return d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PRESENT,
            nullptr,IID_PPV_ARGS(out.GetAddressOf()));
    };
    CHECK(fresh(other,tex));
    auto invalid=tex;
    invalid.Width++;
    CHECK(fresh(wrongSize,invalid));
    invalid=tex;
    invalid.Format=format==DXGI_FORMAT_R8G8B8A8_UNORM?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    CHECK(fresh(wrongFormat,invalid));
    Ref<ID3D12DescriptorHeap> rtv;
    D3D12_DESCRIPTOR_HEAP_DESC dh{};dh.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;dh.NumDescriptors=3;
    CHECK(d->CreateDescriptorHeap(&dh,IID_PPV_ARGS(rtv.GetAddressOf())));
    Ref<ID3D12Resource> images[4],cpu;
    for(int i=0;i<4;i++){
        if(i==1||i==2){tex.Format=DXGI_FORMAT_R11G11B10_FLOAT;tex.Width=i==1?512:514;tex.Height=H;}
        if(i==3){tex.Format=DXGI_FORMAT_R10G10B10A2_UNORM;tex.Width=W;}
        CHECK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,i==3?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(images[i].GetAddressOf())));
        if(i==3)break;
        auto at=rtv->GetCPUDescriptorHandleForHeapStart();at.ptr+=i*d->GetDescriptorHandleIncrementSize(dh.Type);
        d->CreateRenderTargetView(images[i].Get(),nullptr,at);
        const float base[4]={i==1?.25f:0.f,0.f,i==2?.5f:0.f,1.f};
        list->ClearRenderTargetView(at,base,0,nullptr);
        if(i==1||i==2){
            const float edge[4]={0,1,0,1};
            const LONG column=i==1?112:113;
            D3D12_RECT rc{column,300,column+1,302};
            list->ClearRenderTargetView(at,edge,1,&rc);
        }
        if(i==0){
            const unsigned id=137,word=(0xb2u<<16)|(id<<8)|(255u-id);
            float white[]={1,1,1,1};
            for(int j=0;j<24;++j)if((word>>(23-j))&1){
                LONG x=host::marker::col(800,j);
                D3D12_RECT rc{x-2,1,x+3,8};
                list->ClearRenderTargetView(at,white,1,&rc);
            }
            if(dark){
                float blue[]={0,0,1,1};
                D3D12_RECT flag{303,2,315,7};
                list->ClearRenderTargetView(at,blue,1,&flag);
            }
            float green[]={0,1,0,1};
            D3D12_RECT rect{192,220,208,230};
            list->ClearRenderTargetView(at,green,1,&rect);
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={images[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_RENDER_TARGET,i==0?D3D12_RESOURCE_STATE_PRESENT:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&b);
    }
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    constexpr unsigned pitch=(800u*4+255u)&~255u;
    tex={};tex.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;tex.Width=W*H*4+pitch*450;tex.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    tex.Height=tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
    CHECK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(cpu.GetAddressOf())));
    constexpr unsigned slots=rcvr::direct::ringSize;
    if(!comp.supportsSpectator())return 9;
    if(SUCCEEDED(comp.repeatDesktop(list.Get(),0,other.Get())))return 11;
    // Alternate two swapchain images against five XR slots. In particular
    // the same slot must not retain an obsolete SRV after wraparound.
    D3D12_RESOURCE_BARRIER init[2]{};
    init[0].Transition={images[0].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                         D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
    init[1].Transition={other.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                         D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST};
    list->ResourceBarrier(2,init);
    list->CopyResource(other.Get(),images[0].Get());
    for(auto& b:init)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    init[1].Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
    list->ResourceBarrier(2,init);
    // Alternate marker 136 with 137, including the inverse checksum.
    // A cached descriptor referencing yesterday's buffer now fails loudly.
    const auto second=rtv->GetCPUDescriptorHandleForHeapStart();
    d->CreateRenderTargetView(other.Get(),nullptr,second);
    for(int bit:{15,23}){
        const LONG x=host::marker::col(800,bit);
        const float value=bit==15?0.f:1.f;
        const float tint[]={value,value,value,1.f};
        const D3D12_RECT rc{x-2,1,x+3,8};
        list->ClearRenderTargetView(second,tint,1,&rc);
    }
    init[1].Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
    init[1].Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
    list->ResourceBarrier(1,&init[1]);
    std::vector<unsigned> original;
    constexpr unsigned last=2*slots,finish=last+2;
    for(unsigned n=1;n<=finish;++n){
        const bool mono=n>=last;
        auto* back=n%2?other.Get():images[0].Get();
        if(n<=last){
            CHECK(comp.record(list.Get(),(n-1)%slots,images[3].Get(),back,images[1].Get(),images[2].Get(),mono));
        }else{
            const auto retry=[&](UINT slot,ID3D12Resource* resource){
                return comp.repeatDesktop(list.Get(),slot,resource);
            };
            if(SUCCEEDED(retry(slots,back))||SUCCEEDED(retry(0,back))||
               SUCCEEDED(retry(slots-1,wrongSize.Get()))||SUCCEEDED(retry(slots-1,wrongFormat.Get())))return 12;
            // Simulate fresh black/red game frames on alternating buffers.
            const auto at=rtv->GetCPUDescriptorHandleForHeapStart();
            d->CreateRenderTargetView(back,nullptr,at);
            D3D12_RESOURCE_BARRIER clear{};
            clear.Transition={back,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                              D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET};
            list->ResourceBarrier(1,&clear);
            const float blank[]={n==finish?1.f:0.f,0.f,0.f,1.f};
            list->ClearRenderTargetView(at,blank,0,nullptr);
            clear.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
            clear.Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
            list->ResourceBarrier(1,&clear);
            CHECK(retry(slots-1,back));
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={images[3].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource=images[3].Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=cpu.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint={0,{DXGI_FORMAT_R10G10B10A2_UNORM,W,H,1,W*4}};
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        b.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_SOURCE;b.Transition.StateAfter=D3D12_RESOURCE_STATE_COMMON;
        list->ResourceBarrier(1,&b);
        // Last submission must leave XR untouched and replace the black
        // overlay on the real game surface with the blue (right) eye.
        if(mono){
            b.Transition={back,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1,&b);
            from.pResource=back;
            to.PlacedFootprint={W*H*4,{format,800,450,1,pitch}};
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
            b.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_SOURCE;b.Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
            list->ResourceBarrier(1,&b);
        }
        CHECK(list->Close());
        ID3D12CommandList* all[]={list.Get()};queue->ExecuteCommandLists(1,all);
        CHECK(queue->Signal(fence.Get(),n)); CHECK(fence->SetEventOnCompletion(n,ev));
        if(WaitForSingleObject(ev,6000)!=WAIT_OBJECT_0)return 5;
        CHECK(d->GetDeviceRemovedReason());
        void* data=nullptr;CHECK(cpu->Map(0,nullptr,&data));
        auto pixels=static_cast<const unsigned*>(data);
        int id=host::marker::read(pixels+host::marker::row(H)*W,W,12);
        auto left=pixels[W*270+240],right=pixels[W*270+750],hud=pixels[W*256+256];
        bool sharp=true;
        for(unsigned x:{112u,W/2+112u})for(int dx=-1;dx<=1;++dx)
            sharp=sharp&&((pixels[W*300+x+dx]>>10)&1023)==(!dark&&dx==0?1023u:0u);
        if(mono){
            auto px=pixels[W*H+225*pitch/4+400];
            const bool ten=format==DXGI_FORMAT_R10G10B10A2_UNORM;
            const auto blue=ten?(px>>20)&1023:(px>>(format==DXGI_FORMAT_R8G8B8A8_UNORM?16:0))&255;
            if(dark ? blue!=0 : (blue<(ten?745u:184u)||blue>(ten?760u:191u)))return 10;
            if(n==last){
                original.assign(pixels,pixels+W*H+450*pitch/4);
                // Row pitch padding is undefined, compare only active pixels.
                if(!shaderInput)reference=original;
                else {
                    if(std::memcmp(reference.data(),pixels,W*H*4))return 17;
                    for(unsigned row=0;row<450;row++){
                        const auto off=W*H+row*pitch/4;
                        if(std::memcmp(reference.data()+off,pixels+off,800*4))return 18;
                    }
                }
            }
            else {
                if(std::memcmp(original.data(),pixels,W*H*4))return 13;
                for(unsigned row=0;row<450;row++){
                    const auto off=W*H+row*pitch/4;
                    if(std::memcmp(original.data()+off,pixels+off,800*4))return 14;
                }
            }
        }
        cpu->Unmap(0,nullptr);
        if(!sharp)return 7;
        if(n==finish)printf("software pass %u repeats=2 marker=%d left=%08x right=%08x hud=%08x\n",n,id,left,right,hud);
        if(id!=(!mono&&n%2?136:137))return 19;
        if(dark){if((left|right|hud)&0x3fffffffu)return 15;}
        else if((left&1023)<545||(left&1023)>555||((right>>20)&1023)<745||
           ((right>>20)&1023)>760||((hud>>10)&1023)<1000||
           (left&0x3ffffc00u)||(right&0x000fffffu))return 6;
        if(n<finish){CHECK(alloc->Reset());CHECK(list->Reset(alloc.Get(),nullptr));}
    }
    CloseHandle(ev);
    return 0;
}
int main(){
    // Verify that the normalized marker range always contains the three
    // taps of each of the 24 cells, including non-integer scale factors.
    for(unsigned w=640;w<=16384;w+=2)for(int i=0;i<24;i++)for(int dx=-1;dx<=1;dx++){
        unsigned x=host::marker::col(w,i)+dx;
        auto cell=(1000u*x+w/2u-404u*w)/(8u*w);
        const float u=(x+.5f)/float(w);
        if(cell!=unsigned(i)||int(x)-int(((408u+8u*cell)*w)/1000u)!=dx||
           !(u>=.404f&&u<.596f))return 7;
    }
    const DXGI_FORMAT formats[]={DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM};
    for(auto f:formats){
        printf("format %u ",unsigned(f));
        for(const bool dark:{false,true}){
            std::vector<unsigned> reference;
            auto result=run(f,dark,false,reference);
            if(result)return result;
            result=run(f,dark,true,reference);
            if(result)return result;
        }
    }
    printf("PASS DXGI input: XR, HUD, blackout and spectator pixel-identical in all 3 formats\n");
}
