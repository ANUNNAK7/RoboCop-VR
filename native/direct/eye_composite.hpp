#pragma once
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdint>
#include "protocol.hpp"

namespace rcvr::direct {
// The producer fences both queues before reusing a slot, and keeps the UE
// textures alive through execution. Their PIXEL_SHADER_RESOURCE state must
// already have been verified on this queue. Never transition engine textures.
struct EyeComposite {
private:
    template<class T> using Ref=Microsoft::WRL::ComPtr<T>;
    static constexpr UINT slots=ringSize,views=3;
    static constexpr DXGI_FORMAT outputFormat=DXGI_FORMAT_R10G10B10A2_UNORM;
    Ref<ID3D12Device> device_;
    Ref<ID3D12RootSignature> root_;
    Ref<ID3D12PipelineState> pipeline_,spectator_;
    Ref<ID3D12DescriptorHeap> srv_,rtv_;
    Ref<ID3D12Resource> hud_[slots];
    bool desktopRecorded_[slots]{};
    bool sampleBack_=false;
    UINT srvStep_=0,rtvStep_=0;
    UINT sizes_[4]{}; // output width, height, input width, height
    DXGI_FORMAT inputFormat_=DXGI_FORMAT_UNKNOWN;
    // Non-owning identities only. Ring::Slot pins the list, target and eye
    // objects until this slot is replaced. Never retain a swapchain buffer.
    struct Checked {
        ID3D12GraphicsCommandList* list=nullptr;
        ID3D12Resource *target=nullptr,*back=nullptr,*left=nullptr,*right=nullptr;
    } checked_[slots];

    static constexpr const char shader[]=R"rcvr(
        Texture2D<float4> leftView : register(t0);
        Texture2D<float4> rightView : register(t1);
        Texture2D<float4> overlay : register(t2);
        SamplerState linearClamp : register(s0);
        cbuffer Size : register(b0) { uint2 dst; uint2 src; };
        float4 VS(uint id : SV_VertexID) : SV_Position {
            return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1);
        }
        float3 encode(float3 rgb) {
            float3 c = saturate(rgb);
            return lerp(12.92*c, 1.055*pow(c,1./2.4)-.055, step(.0031308,c));
        }
        bool shutter() {
            float3 flag=overlay.Load(int3(uint2(float2(src)*float2(.386,.01)),0)).rgb;
            return flag.b>.85 && max(flag.r,flag.g)<.09;
        }
        float4 PS(float4 screen : SV_Position) : SV_Target {
            uint2 p = uint2(screen.xy);
            float2 uv = screen.xy / float2(dst);

            // display.lua reserves x=[.404,.596), y=[.002,.018). Keep
            // this opaque, including black bits. Match marker::row/col
            // and its three decoder taps, even at non-integer scales.
            if (uv.y < .018 && uv.y >= .002 && uv.x >= .404 && uv.x < .596) {
                uint2 sampleAt = uint2(uv * float2(src));
                if (p.y == dst.y / 100u) {
                    uint i = min(23u, (1000u*p.x + dst.x/2u - 404u*dst.x)/(8u*dst.x));
                    uint pos = 408u + i*8u;
                    int dx = int(p.x) - int((pos*dst.x)/1000u);
                    if (abs(dx) <= 1) {
                        sampleAt.x = uint(int((pos*src.x)/1000u) + dx);
                        sampleAt.y = src.y / 100u;
                    }
                }
                return float4(overlay.Load(int3(sampleAt,0)).rgb,1);
            }

            // The marker is still valid during the blackout. Neither the XR
            // transport nor the spectator needs to fall back to a flat view.
            [branch] if(shutter()) return float4(0,0,0,1);
            // Exact texels. rig.lua reserves one column on each side of the
            // right projection so the two UE targets are unambiguous.
            float3 scene;
            [branch] if (p.x < dst.x/2u)
                scene = leftView.Load(int3(p,0)).rgb;
            else
                scene = rightView.Load(int3(p.x-dst.x/2u+1u,p.y,0)).rgb;
            // FinalColorLDR with TargetGamma=1 is linear. The HUD has
            // already passed through Slate's SDR transfer function.
            float3 hud = overlay.SampleLevel(linearClamp,uv,0).rgb;
            // Retain HUD saturation against sunlit walls. Black carries no
            // opacity in the small overlay. White marker cells bypass this path.
            float3 base=encode(scene);
            float ink=saturate(2.4*(hud.g-max(hud.r,hud.b)));
            return float4(max(base*(1.-ink),hud),1);
        }
        // Draw into the *game* swap chain after saving Slate. Both textures
        // are already available to this command list. No third camera or
        // engine resource state change, and no desktop window to capture.
        float4 Spectator(float4 screen : SV_Position) : SV_Target {
            [branch] if(shutter()) return float4(0,0,0,1);
            float2 at = screen.xy / float2(src);
            float ratio = (float(src.x) * dst.y) / (float(src.y) * dst.x * .5);
            float2 span = float2(min(1.,ratio),min(1.,1./ratio)) * float2(.962,.93);
            float2 q = float2(.50,.515) + (at-.5)*span;
            float2 hudUV = float2(.5+q.x*.5,q.y);
            q.x = (1.+q.x*(dst.x*.5))/(dst.x*.5+2.);
            float3 color = encode(rightView.SampleLevel(linearClamp,q,0).rgb);
            float3 hud = overlay.SampleLevel(linearClamp,hudUV,0).rgb;
            float ink = saturate(2.4*(hud.g-max(hud.r,hud.b)));
            return float4(max(color*(1.-ink),hud),1.);
        }
    )rcvr";

    static bool plain(const D3D12_RESOURCE_DESC& d) noexcept {
        return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
               d.Width>0 && d.Height>0 && d.Width<=D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION &&
               d.Height<=D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION &&
               d.DepthOrArraySize==1 && d.MipLevels==1 &&
               d.SampleDesc.Count==1 && d.SampleDesc.Quality==0 &&
               !(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    }

    static HRESULT makeRoot(ID3DBlob** result) noexcept {
        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors=views;
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        params[0].DescriptorTable={1,&range};
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        params[1].Constants={0,0,4};
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy=1;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC d{};
        d.NumParameters=2;
        d.pParameters=params;
        d.NumStaticSamplers=1;
        d.pStaticSamplers=&sampler;
        return D3D12SerializeRootSignature(&d,D3D_ROOT_SIGNATURE_VERSION_1,result,nullptr);
    }

    static HRESULT compile(const char* entry,const char* profile,ID3DBlob** out) noexcept {
        return D3DCompile(shader,sizeof(shader)-1,"RCVR-eye",nullptr,nullptr,entry,profile,
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,out,nullptr);
    }
    HRESULT createPipeline() noexcept {
        Ref<ID3DBlob> sig,vs,ps;
        HRESULT hr=makeRoot(sig.GetAddressOf());
        if(FAILED(hr))return hr;
        hr=device_->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),
                                      IID_PPV_ARGS(root_.GetAddressOf()));
        if(FAILED(hr))return hr;
        if(FAILED(hr=compile("VS","vs_5_0",vs.GetAddressOf())))return hr;
        if(FAILED(hr=compile("PS","ps_5_0",ps.GetAddressOf())))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.pRootSignature=root_.Get();
        p.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        p.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        p.SampleMask=~UINT{0};
        auto& rt=p.BlendState.RenderTarget[0];
        rt.SrcBlend=rt.SrcBlendAlpha=D3D12_BLEND_ONE;
        rt.DestBlend=rt.DestBlendAlpha=D3D12_BLEND_ZERO;
        rt.BlendOp=rt.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        rt.LogicOp=D3D12_LOGIC_OP_NOOP;
        rt.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable=TRUE;
        auto& ds=p.DepthStencilState;
        ds.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        ds.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,
                      D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        ds.BackFace=ds.FrontFace;
        p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.NumRenderTargets=1;
        p.RTVFormats[0]=outputFormat;
        p.SampleDesc.Count=1;
        hr=device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(pipeline_.GetAddressOf()));
        if(FAILED(hr))return hr;
        Ref<ID3DBlob> monitor;
        if(SUCCEEDED(compile("Spectator","ps_5_0",monitor.GetAddressOf()))){
            p.PS={monitor->GetBufferPointer(),monitor->GetBufferSize()};
            p.RTVFormats[0]=inputFormat_;
            if(FAILED(device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(spectator_.GetAddressOf()))))
                spectator_.Reset();
        }
        return S_OK;
    }

    static D3D12_RESOURCE_BARRIER change(ID3D12Resource* resource,
            D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) noexcept {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        return b;
    }
    static bool viewable(const D3D12_RESOURCE_DESC& d) noexcept {
        return plain(d) && d.Format==DXGI_FORMAT_R11G11B10_FLOAT &&
               !(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }
    bool owns(ID3D12DeviceChild* obj) const noexcept {
        Ref<ID3D12Device> dev;
        if(FAILED(obj->GetDevice(IID_PPV_ARGS(dev.GetAddressOf())))||!dev)return false;
        if(dev.Get()==device_.Get())return true;
        // ReShade can return a proxy from a game resource's GetDevice.
        // init_resource and finish already require the same ReShade device.
        // D3D12CreateDevice identifies a process-local device by adapter LUID.
        const auto a=dev->GetAdapterLuid(),b=device_->GetAdapterLuid();
        return (a.LowPart||a.HighPart)&&a.LowPart==b.LowPart&&a.HighPart==b.HighPart&&
            dev->GetNodeCount()==device_->GetNodeCount()&&SUCCEEDED(dev->GetDeviceRemovedReason());
    }

public:
    HRESULT init(ID3D12Device* device,const D3D12_RESOURCE_DESC& back,
                 UINT outWidth,UINT outHeight,bool shaderInput=false) noexcept {
        if(!device)return E_POINTER;
        if(device_)return E_UNEXPECTED;
        if(!plain(back)||back.Width<320||back.Height<200||outWidth<640||outHeight<200||
           (outWidth&1u)||outWidth>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION||
           outHeight>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)return E_INVALIDARG;
        if(back.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&back.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&
           back.Format!=DXGI_FORMAT_R10G10B10A2_UNORM)return DXGI_ERROR_UNSUPPORTED;
        device_=device;
        sizes_[0]=outWidth;sizes_[1]=outHeight;
        sizes_[2]=UINT(back.Width);sizes_[3]=back.Height;
        inputFormat_=back.Format;

        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        heap.NumDescriptors=slots*views;
        HRESULT hr=device_->CreateDescriptorHeap(&heap,IID_PPV_ARGS(srv_.GetAddressOf()));
        if(FAILED(hr))return hr;
        srvStep_=device_->GetDescriptorHandleIncrementSize(heap.Type);
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        heap.NumDescriptors=2*slots;
        hr=device_->CreateDescriptorHeap(&heap,IID_PPV_ARGS(rtv_.GetAddressOf()));
        if(FAILED(hr))return hr;
        rtvStep_=device_->GetDescriptorHandleIncrementSize(heap.Type);

        D3D12_HEAP_PROPERTIES props{};
        props.Type=D3D12_HEAP_TYPE_DEFAULT;
        props.CreationNodeMask=props.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC tex{};
        tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        tex.Width=back.Width;tex.Height=back.Height;
        tex.MipLevels=tex.DepthOrArraySize=1;
        tex.Format=back.Format;
        tex.SampleDesc.Count=1;
        // When DXGI explicitly allows input views, render the spectator
        // into its repeat cache and read Slate directly from the backbuffer.
        // Never request different swap-chain usage or reinterpret its format.
        sampleBack_=shaderInput&&!(back.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)&&
            (back.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        if(sampleBack_)tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        for(auto& image:hud_){
            hr=device_->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&tex,
                D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(image.GetAddressOf()));
            if(FAILED(hr))return hr;
        }
        return createPipeline();
    }

    bool supportsSpectator() const noexcept {return spectator_.Get()!=nullptr;}
    bool samplesBack() const noexcept {return sampleBack_;}
    // The owner supplies the last successfully submitted spectator slot
    // on the same DIRECT queue. This list never needs a UE or XR texture.
    HRESULT repeatDesktop(ID3D12GraphicsCommandList* list,UINT slot,ID3D12Resource* back) noexcept {
        if(!list||!back)return E_POINTER;
        if(slot>=slots)return E_INVALIDARG;
        if(!spectator_||!desktopRecorded_[slot])return E_UNEXPECTED;
        const auto src=back->GetDesc();
        if(!plain(src)||src.Format!=inputFormat_||src.Width!=sizes_[2]||src.Height!=sizes_[3]||
           !(src.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||
           !owns(list)||!owns(back))return E_INVALIDARG;
        for(const auto& item:checked_)if(back==item.target||back==item.left||back==item.right)return E_INVALIDARG;
        auto* saved=hud_[slot].Get();
        D3D12_RESOURCE_BARRIER barriers[]={
            change(saved,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE),
            change(back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST)
        };
        list->ResourceBarrier(2,barriers);
        list->CopyResource(back,saved);
        barriers[0]=change(saved,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        barriers[1]=change(back,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(2,barriers);
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,UINT slot,ID3D12Resource* target,
                   ID3D12Resource* back,ID3D12Resource* left,ID3D12Resource* right,bool desktop=false) noexcept {
        if(!pipeline_)return E_UNEXPECTED;
        if(!list||!target||!back||!left||!right)return E_POINTER;
        if(slot>=slots||left==right||back==target||back==left||back==right||target==left||target==right)
            return E_INVALIDARG;
        auto& known=checked_[slot];
        if(list!=known.list&&(!owns(list)||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT))
            return MAKE_HRESULT(1,FACILITY_ITF,0x601);
        if(back!=known.back){
            const auto src=back->GetDesc();
            if(!plain(src)||src.Format!=inputFormat_||src.Width!=sizes_[2]||
               src.Height!=sizes_[3]||!owns(back)||(sampleBack_&&(src.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)))
                return MAKE_HRESULT(1,FACILITY_ITF,0x602);
        }
        auto* hud=hud_[slot].Get();
        auto table=srv_->GetGPUDescriptorHandleForHeapStart();
        auto rtv=rtv_->GetCPUDescriptorHandleForHeapStart();
        table.ptr+=slot*views*srvStep_;
        rtv.ptr+=slot*rtvStep_;
        if(target!=known.target){
            const auto dst=target->GetDesc();
            if(!plain(dst)||dst.Format!=outputFormat||dst.Width!=sizes_[0]||dst.Height!=sizes_[1]||
               !(dst.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)||!owns(target))return MAKE_HRESULT(1,FACILITY_ITF,0x603);
        }
        if(left!=known.left||right!=known.right){
            const auto l=left->GetDesc(),r=right->GetDesc();
            if(!viewable(l)||!viewable(r)||l.Height!=r.Height||
               l.Width*2!=sizes_[0]||l.Height!=sizes_[1]||r.Width!=l.Width+2||!owns(left)||!owns(right))return MAKE_HRESULT(1,FACILITY_ITF,0x604);
            auto srv=srv_->GetCPUDescriptorHandleForHeapStart();
            srv.ptr+=slot*views*srvStep_;
            device_->CreateShaderResourceView(left,nullptr,srv);
            srv.ptr+=srvStep_;
            device_->CreateShaderResourceView(right,nullptr,srv);
        }
        // The rotating DXGI backbuffer index is independent of the shared
        // ring index. Only the current slot's descriptors may be rewritten.
        if(sampleBack_?back!=known.back:!known.back){
            auto srv=srv_->GetCPUDescriptorHandleForHeapStart();
            srv.ptr+=(slot*views+2)*srvStep_;
            device_->CreateShaderResourceView(sampleBack_?back:hud,nullptr,srv);
        }
        if(target!=known.target)device_->CreateRenderTargetView(target,nullptr,rtv);
        known={list,target,back,left,right};

        desktop=desktop&&supportsSpectator();
        // Keep the original HUD intact through both draws. Each slot ends
        // in its creation state and is never reused across a live fence.
        D3D12_RESOURCE_BARRIER barriers[3]={
            change(back,D3D12_RESOURCE_STATE_PRESENT,sampleBack_?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE),
            change(target,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET)
        };
        if(sampleBack_){
            if(desktop)barriers[2]=change(hud,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
            list->ResourceBarrier(desktop?3u:2u,barriers);
        }else{
            list->ResourceBarrier(2,barriers);
            list->CopyResource(hud,back);
            barriers[0]=change(back,D3D12_RESOURCE_STATE_COPY_SOURCE,desktop?D3D12_RESOURCE_STATE_RENDER_TARGET:D3D12_RESOURCE_STATE_PRESENT);
            barriers[1]=change(hud,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            list->ResourceBarrier(2,barriers);
        }

        const D3D12_VIEWPORT vp{0,0,float(sizes_[0]),float(sizes_[1]),0,1};
        const D3D12_RECT rect{0,0,LONG(sizes_[0]),LONG(sizes_[1])};
        list->SetPipelineState(pipeline_.Get());
        list->SetGraphicsRootSignature(root_.Get());
        ID3D12DescriptorHeap* heaps[]={srv_.Get()};
        list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,table);
        list->SetGraphicsRoot32BitConstants(1,4,sizes_,0);
        list->RSSetViewports(1,&vp);
        list->RSSetScissorRects(1,&rect);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);

        if(desktop){
            D3D12_CPU_DESCRIPTOR_HANDLE view=rtv;
            view.ptr+=slots*rtvStep_;
            device_->CreateRenderTargetView(sampleBack_?hud:back,nullptr,view);
            const D3D12_VIEWPORT out{0,0,float(sizes_[2]),float(sizes_[3]),0,1};
            const D3D12_RECT clip{0,0,LONG(sizes_[2]),LONG(sizes_[3])};
            list->SetPipelineState(spectator_.Get());
            list->RSSetViewports(1,&out);
            list->RSSetScissorRects(1,&clip);
            list->OMSetRenderTargets(1,&view,FALSE,nullptr);
            list->DrawInstanced(3,1,0,0);
            barriers[2]=change(sampleBack_?hud:back,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        barriers[0]=change(target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);
        barriers[1]=change(sampleBack_?back:hud,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            sampleBack_&&!desktop?D3D12_RESOURCE_STATE_PRESENT:D3D12_RESOURCE_STATE_COPY_DEST);
        list->ResourceBarrier(desktop?3u:2u,barriers);
        if(desktop){
            // Both shaders have consumed the HUD. Reuse its private
            // desktop-sized storage instead of retaining a backbuffer.
            if(sampleBack_){
                list->CopyResource(back,hud);
                barriers[0]=change(back,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PRESENT);
                barriers[1]=change(hud,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
                list->ResourceBarrier(2,barriers);
            }else{
                list->CopyResource(hud,back);
                auto flip=change(back,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PRESENT);
                list->ResourceBarrier(1,&flip);
            }
        }
        desktopRecorded_[slot]=desktop;
        return S_OK;
    }
};
}
