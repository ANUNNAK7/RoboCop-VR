#pragma once
#include "passes.hpp"
#include "../readout/private_planes.hpp"
#include <d3dcompiler.h>
#include <cstring>

namespace rcvr::fg::metadata::coverage {
// A rejection gate for the two observed UE raster encodings. Neither the
// absence of UI nor the motion interpretation can be proven by this test.
constexpr unsigned tiles=24,samples=tiles*256;
struct Counts {
    unsigned depth[2],invalid[2],motion[2],background[2],saturated[2],onSky[2];
    unsigned differentDepth,differentMotion,disjoint,stamp;
};
static_assert(sizeof(Counts)==64);
enum class Reason {
    unknown, clear, badDepth, emptyDepth, partialDepth, noBackground,
    emptyMotion, partialMotion, badMotion, duplicate, malformed
};
struct Report {
    passes::Frame frame{};
    Counts counts{};
    unsigned depthEyes{},motionEyes{};
    Reason reason{Reason::unknown};
};
// Only positive reversed Z contributes to the geometry totals. A zero is
// valid sky. Sparse zero velocity is normal even over fully covered terrain.
inline Reason evaluate(Report& report)noexcept{
    const auto& c=report.counts;
    report.depthEyes=report.motionEyes=0;
    if(c.differentDepth>samples||c.differentMotion>samples||c.disjoint>samples)return Reason::malformed;
    for(unsigned i=0;i<2;++i){
        if(c.depth[i]>samples||c.invalid[i]>samples||c.motion[i]>samples||
           c.saturated[i]>c.motion[i]||c.onSky[i]>c.motion[i]||c.background[i]>c.depth[i]||
           c.depth[i]-c.background[i]!=c.motion[i]-c.onSky[i])return Reason::malformed;
    }
    for(unsigned i=0;i<2;++i){
        if(!c.invalid[i]&&c.depth[i]>=32)report.depthEyes|=1u<<i;
        if(c.motion[i])report.motionEyes|=1u<<i;
    }
    if(c.invalid[0]||c.invalid[1])return Reason::badDepth;
    if(report.depthEyes!=3)return Reason::emptyDepth;
    if(c.background[0]<16&&c.background[1]<16)return Reason::noBackground;
    if(c.disjoint>96&&c.disjoint*4>c.depth[0]+c.depth[1])return Reason::partialDepth;
    for(unsigned i=0;i<2;++i){
        if(c.depth[i]*3<c.depth[1-i])return Reason::partialDepth;
        // The observed early prepass only covers movable geometry. Treat
        // extremely little static geometry as inconclusive, even if symmetric.
        if(c.background[i]<16||c.background[i]*32<c.depth[i])return Reason::noBackground;
    }
    if(report.motionEyes!=3)return Reason::emptyMotion;
    for(unsigned i=0;i<2;++i){
        if(c.motion[1-i]>96&&c.motion[i]*8<c.motion[1-i])return Reason::partialMotion;
        if(c.saturated[i]*4>c.motion[i]*3)return Reason::badMotion;
    }
    if(!c.differentDepth&&!c.differentMotion)return Reason::duplicate;
    return Reason::clear;
}

class Probe {
    template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
    using Selection=passes::Selection;
    static constexpr unsigned bytes=sizeof(Counts)*tiles;
    struct State {
        Ref<ID3D12Device> device;
        Ref<ID3D12RootSignature> root;
        Ref<ID3D12PipelineState> pso;
        Ref<ID3D12DescriptorHeap> heap;
        Ref<ID3D12Resource> counters,readback,z,mv;
        Ref<ID3D12Fence> fence,produced;
        Ref<ID3D12CommandQueue> queue;
        Selection selection{};
        uint64_t ordinal{};
        bool busy{},attempted{},sent{};
        void clear()noexcept{z.Reset();mv.Reset();queue.Reset();produced.Reset();selection={};busy=attempted=sent=false;}
    };
    std::unique_ptr<State> s_;
    static constexpr char shader[]=R"hlsl(
cbuffer Layout : register(b0) { uint width,height,rightX,stamp; };
Texture2D<float> depthIn : register(t0);
Texture2D<float4> motionIn : register(t1);
RWByteAddressBuffer totals : register(u0);
groupshared uint4 a[256],b[256],c[256],d[256];
bool invalidZ(float z) {
    return (asuint(z)&0x7f800000u)==0x7f800000u || z<0 || z>1;
}
bool clipped(float2 v){return v.x>0 && (v.x==1 || v.y==0 || v.y==1);}
[numthreads(16,16,1)]
void main(uint3 p:SV_DispatchThreadID, uint3 g:SV_GroupID, uint i:SV_GroupIndex) {
    // Sample within each view, never the seam or the padding rows. Small
    // phase changes avoid testing only the same columns across all frames.
    uint2 phase=uint2(1+stamp%3,1+(stamp/3)%3);
    uint2 xy=((4*p.xy+phase)*uint2(width,height))/uint2(384,256);
    uint3 l=uint3(xy,0),r=l+uint3(rightX,0,0);
    float z0=depthIn.Load(l),z1=depthIn.Load(r);
    float2 v0=motionIn.Load(l).xy,v1=motionIn.Load(r).xy;
    bool f0=z0>0,f1=z1>0,m0=v0.x>0,m1=v1.x>0;
    a[i]=uint4(f0,f1,invalidZ(z0),invalidZ(z1));
    b[i]=uint4(m0,m1,f0&&!m0,f1&&!m1);
    c[i]=uint4(clipped(v0),clipped(v1),m0&&!f0,m1&&!f1);
    d[i]=uint4(asuint(z0)!=asuint(z1),any(v0!=v1),f0!=f1,0);
    GroupMemoryBarrierWithGroupSync();
    [unroll]for(uint n=128;n>0;n/=2){
        if(i<n){a[i]+=a[i+n];b[i]+=b[i+n];c[i]+=c[i+n];d[i]+=d[i+n];}
        GroupMemoryBarrierWithGroupSync();
    }
    if(i==0){
        uint at=64*(g.y*6+g.x);
        totals.Store4(at,a[0]);totals.Store4(at+16,b[0]);
        totals.Store4(at+32,c[0]);totals.Store4(at+48,uint4(d[0].xyz,stamp));
    }
}
)hlsl";
    static bool valid(ID3D12Device* d,ID3D12Resource* p,DXGI_FORMAT format,const passes::Candidate& c){
        if(!readout::planes::belongs(d,p))return false;
        auto desc=p->GetDesc();
        return desc.Format==format&&desc.Flags==D3D12_RESOURCE_FLAG_NONE&&desc.MipLevels==1&&
               readout::planes::shape(desc,c.atlasWidth,c.atlasHeight);
    }
    static bool same(const Selection& a,const Selection& b)noexcept{
        return a.queue==b.queue&&a.z.same(b.z)&&a.mv.same(b.mv)&&a.rgb.same(b.rgb)&&
               passes::geometry(a.scene,b.scene)&&a.scene.depth==b.scene.depth&&
               a.scene.motion==b.scene.motion&&a.scene.color==b.scene.color&&passes::sane(b.scene);
    }
public:
    Probe()=default;
    Probe(const Probe&)=delete;
    Probe& operator=(const Probe&)=delete;
    ~Probe(){if(s_&&s_->busy)(void)s_.release();} // Owner must drain before unload.
    HRESULT init(ID3D12Device* d,ID3DBlob** diagnostics=nullptr){
        if(!d||s_||d->GetNodeCount()!=1)return E_INVALIDARG;
        std::unique_ptr<State> s(new(std::nothrow)State{});
        if(!s)return E_OUTOFMEMORY;
        s->device=d;
        Ref<ID3DBlob> code,desc;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"RCVR private stereo coverage",nullptr,nullptr,"main","cs_5_0",
                              D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,diagnostics);
        if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable={1,&range};
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants={0,0,4};
        params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        params[2].Descriptor={0,0};
        D3D12_ROOT_SIGNATURE_DESC signature{3,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        hr=D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&desc,nullptr);
        if(FAILED(hr))return hr;
        hr=d->CreateRootSignature(0,desc->GetBufferPointer(),desc->GetBufferSize(),IID_PPV_ARGS(&s->root));
        if(FAILED(hr))return hr;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature=s->root.Get();
        pipeline.CS={code->GetBufferPointer(),code->GetBufferSize()};
        hr=d->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&s->pso));
        if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        hr=d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s->heap));
        if(FAILED(hr))return hr;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes;buffer.Height=buffer.SampleDesc.Count=1;
        buffer.MipLevels=buffer.DepthOrArraySize=1;
        buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        buffer.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        hr=d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                      nullptr,IID_PPV_ARGS(&s->counters));
        if(FAILED(hr))return hr;
        heap.Type=D3D12_HEAP_TYPE_READBACK;buffer.Flags=D3D12_RESOURCE_FLAG_NONE;
        hr=d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
                                      nullptr,IID_PPV_ARGS(&s->readback));
        if(FAILED(hr))return hr;
        hr=d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s->fence));
        if(FAILED(hr))return hr;
        s_=std::move(s);
        return S_OK;
    }
    // Dedicated DIRECT list only. The reader keeps the private pair pinned
    // until completion. No transition or write is issued to either input.
    HRESULT record(ID3D12GraphicsCommandList* list,const Selection& candidate,const readout::PlaneView& planes){
        if(!s_||!list)return E_INVALIDARG;
        auto& s=*s_;
        if(s.busy)return E_PENDING;
        auto* d=s.device.Get();
        const auto& scene=candidate.scene;
        const auto& frame=candidate.z.frame;
        if(!passes::validSelection(candidate)||
           planes.ordinal!=frame.source||planes.state!=readout::planes::read||
           list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!readout::planes::belongs(d,list)||
           !readout::planes::belongs(d,planes.produced)||
           !valid(d,planes.depth,DXGI_FORMAT_R32_FLOAT,scene)||
           !valid(d,planes.velocity,DXGI_FORMAT_R16G16B16A16_UNORM,scene))return E_INVALIDARG;
        const auto done=planes.produced->GetCompletedValue();
        if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(done<planes.ordinal)return E_PENDING;
        if(done!=planes.ordinal||s.ordinal>=UINT64_MAX-1)return E_INVALIDARG;
        s.selection=candidate;s.z=planes.depth;s.mv=planes.velocity;s.produced=planes.produced;
        s.busy=true;++s.ordinal;
        auto cpu=s.heap->GetCPUDescriptorHandleForHeapStart();
        d->CreateShaderResourceView(planes.depth,nullptr,cpu);
        cpu.ptr+=d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        d->CreateShaderResourceView(planes.velocity,nullptr,cpu);
        ID3D12DescriptorHeap* heap=s.heap.Get();
        list->SetDescriptorHeaps(1,&heap);
        list->SetComputeRootSignature(s.root.Get());
        list->SetPipelineState(s.pso.Get());
        list->SetComputeRootDescriptorTable(0,s.heap->GetGPUDescriptorHandleForHeapStart());
        unsigned layout[]{scene.width,scene.height,scene.x,unsigned(s.ordinal)};
        list->SetComputeRoot32BitConstants(1,4,layout,0);
        list->SetComputeRootUnorderedAccessView(2,s.counters->GetGPUVirtualAddress());
        list->Dispatch(6,4,1);
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={s.counters.Get(),0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&b);
        list->CopyBufferRegion(s.readback.Get(),0,s.counters.Get(),0,bytes);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        list->ResourceBarrier(1,&b);
        return S_OK;
    }
    // Use this only after discarding a list which was NEVER executed.
    HRESULT discardUnsubmitted(){
        if(!s_||!s_->busy||s_->attempted)return E_UNEXPECTED;
        s_->clear();return S_OK;
    }
    HRESULT submitted(ID3D12CommandQueue* queue){
        if(!s_||!s_->busy||s_->attempted)return E_UNEXPECTED;
        auto& s=*s_;s.attempted=true;
        if(!readout::planes::direct(s.device.Get(),queue))return E_INVALIDARG;
        s.queue=queue;
        const auto hr=queue->Signal(s.fence.Get(),s.ordinal);
        s.sent=hr==S_OK;
        return hr;
    }
    // Poll with the original immutable selection, even if the source became
    // obsolete. S_OK means counters are ready. Inspect Report::reason next.
    HRESULT poll(const Selection& candidate,Report& out){
        out={};
        if(!s_||!s_->busy)return E_UNEXPECTED;
        auto& s=*s_;
        if(!same(s.selection,candidate))return E_INVALIDARG;
        if(!s.sent)return s.attempted?E_FAIL:E_PENDING;
        auto hr=readout::planes::passed(s.fence.Get(),s.ordinal);
        if(hr!=S_OK)return hr;
        const auto actual=s.produced->GetCompletedValue();
        if(actual!=candidate.z.frame.source){
            s.clear();
            return actual==UINT64_MAX?DXGI_ERROR_DEVICE_REMOVED:E_INVALIDARG;
        }
        void* mapped=nullptr;
        D3D12_RANGE read{0,bytes},empty{0,0};
        hr=s.readback->Map(0,&read,&mapped);
        if(FAILED(hr)){s.clear();return hr;}
        unsigned totals[16]{};
        for(unsigned i=0;i<tiles;++i){
            unsigned values[16];
            std::memcpy(values,static_cast<const unsigned char*>(mapped)+sizeof(Counts)*i,sizeof(values));
            if(values[15]!=unsigned(s.ordinal))hr=E_FAIL;
            for(unsigned k=0;k<15;++k){
                if(values[k]>256)hr=E_FAIL;
                totals[k]+=values[k];
            }
        }
        s.readback->Unmap(0,&empty);
        if(hr==S_OK){
            totals[15]=unsigned(s.ordinal);
            std::memcpy(&out.counts,totals,sizeof(totals));
            out.frame=candidate.z.frame;
            out.reason=evaluate(out);
            if(out.reason!=Reason::clear)out.depthEyes=out.motionEyes=0;
        }
        s.clear();
        return hr;
    }
};
} // namespace rcvr::fg::metadata::coverage
