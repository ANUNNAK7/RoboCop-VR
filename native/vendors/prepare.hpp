#pragma once
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>

namespace rcvr::fg {
// The producer must supply a verified encoding. Deliberately no default
// UE version -> packed scale mapping. A float SR input may be dense and
// static-camera pixels can legitimately have zero velocity.
enum class Encoding : unsigned { unknown, dense, sparseZero };
enum class Curve : unsigned { affine, ueLinear, ueSignedSquare };
struct alignas(16) Params {
    unsigned x{},y{},width{},height{};
    Encoding encoding{};
    Curve curve{};
    void packedUE(Curve c){
        encoding=Encoding::sparseZero;curve=c;
        scale[0]=-.5f*width;scale[1]=.5f*height;
        bias[0]=bias[1]=32767.f/65535.f;
    }
    float scale[2]{}; // convert (raw - bias) to current -> previous render pixels
    float bias[2]{},jitterCorrection[2]{};
    float clipToPrevious[4][4]{}; // unjittered, row vectors, per eye
    bool valid(unsigned atlasWidth,unsigned atlasHeight)const{
        if(!width||!height||atlasWidth>16384||atlasHeight>16384||
           width>atlasWidth||height>atlasHeight||x>atlasWidth-width||y>atlasHeight-height||
           (encoding!=Encoding::dense&&encoding!=Encoding::sparseZero))return false;
        if(curve!=Curve::affine&&((curve!=Curve::ueLinear&&curve!=Curve::ueSignedSquare)||
           encoding!=Encoding::sparseZero||scale[0]!=-.5f*width||scale[1]!=.5f*height||
           bias[0]!=32767.f/65535.f||bias[1]!=bias[0]))return false;
        for(unsigned k=0;k<2;++k)if(!std::isfinite(scale[k])||!scale[k]||
            !std::isfinite(bias[k])||!std::isfinite(jitterCorrection[k]))return false;
        float sum=0;
        for(auto& row:clipToPrevious)for(float v:row)sum+=std::abs(v);
        return std::isfinite(sum)&&(sum>0||encoding==Encoding::dense);
    }
};
static_assert(sizeof(Params)==112);
struct Prepare {
    template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
    Ref<ID3D12RootSignature> root;
    Ref<ID3D12PipelineState> pso;
    static constexpr char shader[]=R"hlsl(
cbuffer Eye : register(b0) {
    uint2 origin, extent;
    uint encoding, curve;
    float2 scale;
    float2 bias, jitterCorrection;
    row_major float4x4 toPrev;
};
Texture2D<float> depthIn : register(t0);
Texture2D<float2> velocityIn : register(t1);
RWTexture2D<float> depthOut : register(u0);
RWTexture2D<float2> velocityOut : register(u1);

[numthreads(8,8,1)]
void main(uint3 p:SV_DispatchThreadID) {
    if(any(p.xy>=extent))return;
    uint3 at=uint3(origin+p.xy,0);
    float z=depthIn.Load(at);
    float2 raw=velocityIn.Load(at);
    float2 decoded=raw-bias;
    if(curve!=0)decoded/=.2495;
    if(curve==2)decoded*=abs(decoded)*.5;
    float2 v=decoded*scale+jitterCorrection;
    if(encoding==2&&(curve!=0?raw.x==0:all(raw==0))){
        // Depth unprojection uses eye-local NDC, never the atlas width.
        float2 uv=(float2(p.xy)+.5)/float2(extent);
        float2 ndc=uv*float2(2,-2)+float2(-1,1);
        float4 prev=mul(float4(ndc,z,1),toPrev);
        v=prev.w>1.e-6 ? (prev.xy/prev.w-ndc)*float2(.5,-.5)*float2(extent) : 0;
    }
    depthOut[p.xy]=isfinite(z)?saturate(z):0;
    velocityOut[p.xy]=all(isfinite(v))?v:0;
}
)hlsl";
    HRESULT init(ID3D12Device* device,ID3DBlob** diagnostics=nullptr){
        if(!device||pso)return E_INVALIDARG;
        Ref<ID3DBlob> code,desc;
        auto hr=D3DCompile(shader,sizeof(shader)-1,"RCVR FG Prepare",nullptr,nullptr,"main","cs_5_0",
                           D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,diagnostics);
        if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,2,0,0,2}};
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable={2,ranges};
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants={0,0,sizeof(Params)/4};
        D3D12_ROOT_SIGNATURE_DESC d{2,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        hr=D3D12SerializeRootSignature(&d,D3D_ROOT_SIGNATURE_VERSION_1,&desc,nullptr);
        if(FAILED(hr))return hr;
        hr=device->CreateRootSignature(0,desc->GetBufferPointer(),desc->GetBufferSize(),IID_PPV_ARGS(root.ReleaseAndGetAddressOf()));
        if(FAILED(hr))return hr;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature=root.Get();
        pipeline.CS={code->GetBufferPointer(),code->GetBufferSize()};
        return device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(pso.GetAddressOf()));
    }
    // Private shader-visible heap of 8 descriptors. Every group of four
    // references the same two immutable inputs and unique per-eye outputs.
    // Caller owns all state transitions and retains heap + resources until fence.
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12DescriptorHeap* heap,UINT stride,
                   unsigned atlasWidth,unsigned atlasHeight,const Params (&eye)[2])const{
        if(!pso||!list||!heap||!stride||!eye[0].valid(atlasWidth,atlasHeight)||
           !eye[1].valid(atlasWidth,atlasHeight)||eye[0].width!=eye[1].width||
           eye[0].height!=eye[1].height||eye[0].encoding!=eye[1].encoding||eye[0].curve!=eye[1].curve||
           eye[0].x+eye[0].width>eye[1].x||eye[0].y!=eye[1].y)return E_INVALIDARG;
        auto desc=heap->GetDesc();
        if(desc.NumDescriptors<8||desc.Type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV||
            !(desc.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE))return E_INVALIDARG;
        auto gpu=heap->GetGPUDescriptorHandleForHeapStart();
        list->SetDescriptorHeaps(1,&heap);
        list->SetComputeRootSignature(root.Get());
        list->SetPipelineState(pso.Get());
        for(auto& p:eye){
            list->SetComputeRootDescriptorTable(0,gpu);
            list->SetComputeRoot32BitConstants(1,sizeof(p)/4,&p,0);
            list->Dispatch((p.width+7)/8,(p.height+7)/8,1);
            gpu.ptr+=4*stride;
        }
        return S_OK;
    }
};
}
