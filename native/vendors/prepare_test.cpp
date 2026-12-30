#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <dxgi1_4.h>
#include "prepare.hpp"
#include <cstdio>
#include <cstring>

using namespace rcvr::fg;
template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
#define TRY(e) do{auto result=(e);if(FAILED(result)){std::printf("HRESULT %08lx line %d\n",static_cast<unsigned long>(result),__LINE__);return 1;}}while(false)
#define VERIFY(e) do{if(!(e)){std::printf("check %d\n",__LINE__);return 2;}}while(false)

int main(){
    Ref<IDXGIFactory4> factory;
    TRY(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    TRY(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    TRY(adapter->GetDesc1(&desc));
    VERIFY((desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&desc.VendorId==0x1414);
    Ref<ID3D12Device> d;
    TRY(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    Prepare prep;
    Ref<ID3DBlob> diag;
    auto init=prep.init(d.Get(),&diag);
    if(diag)std::printf("%s\n",static_cast<const char*>(diag->GetBufferPointer()));
    TRY(init);
    D3D12_COMMAND_QUEUE_DESC qd{};
    Ref<ID3D12CommandQueue> queue;
    TRY(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
    Ref<ID3D12CommandAllocator> alloc;
    TRY(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;
    TRY(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    Ref<ID3D12DescriptorHeap> heap;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,8,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
    TRY(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));
    UINT stride=d->GetDescriptorHandleIncrementSize(hd.Type);
    // Odd crop and two texels of padding prevent a half-atlas assumption.
    constexpr unsigned W=11,H=9,AW=26,AH=11,Pitch=256,Block=4096;
    Ref<ID3D12Resource> images[6],upload,readback;
    auto make=[&](Ref<ID3D12Resource>& r,D3D12_HEAP_TYPE type,D3D12_RESOURCE_DESC tex,D3D12_RESOURCE_STATES state){
        D3D12_HEAP_PROPERTIES props{};
        props.Type=type;props.CreationNodeMask=props.VisibleNodeMask=1;
        return d->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&tex,state,nullptr,IID_PPV_ARGS(&r));
    };
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    tex.Width=Block*4;tex.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    tex.Height=tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
    TRY(make(upload,D3D12_HEAP_TYPE_UPLOAD,tex,D3D12_RESOURCE_STATE_GENERIC_READ));
    TRY(make(readback,D3D12_HEAP_TYPE_READBACK,tex,D3D12_RESOURCE_STATE_COPY_DEST));
    unsigned char* cpu=nullptr;
    D3D12_RANGE empty{0,0};
    TRY(upload->Map(0,&empty,reinterpret_cast<void**>(&cpu)));
    std::memset(cpu,0,Block*4);
    Params eyes[2]{};
    for(unsigned i=0;i<2;++i){
        auto& e=eyes[i];
        e.x=1+i*13;e.y=1;e.width=W;e.height=H;
        e.encoding=Encoding::sparseZero;
        e.scale[0]=4;e.scale[1]=-2;
        e.bias[0]=e.bias[1]=.5f;
        for(unsigned j=0;j<4;++j)e.clipToPrevious[j][j]=1;
        e.clipToPrevious[3][0]=i?.5f:-.5f;
        for(unsigned y=1;y<=H;++y){
            auto* z=reinterpret_cast<float*>(cpu+y*Pitch);
            auto* mv=reinterpret_cast<float*>(cpu+Block+y*Pitch);
            for(unsigned x=e.x;x<e.x+W;++x){
                z[x]=i?.75f:.25f;
                if(x!=e.x){mv[2*x]=i?.75f:.25f;mv[2*x+1]=.75f;}
            }
        }
    }
    upload->Unmap(0,nullptr);
    auto barrier=[&](unsigned i,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={images[i].Get(),0,before,after};cmd->ResourceBarrier(1,&b);
    };
    auto copy=[&](unsigned i,bool toTexture){
        D3D12_TEXTURE_COPY_LOCATION buf{},image{};
        image.pResource=images[i].Get();
        buf.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        buf.pResource=toTexture?upload.Get():readback.Get();
        auto spec=image.pResource->GetDesc();
        buf.PlacedFootprint={Block*(toTexture?i:i-2),{spec.Format,UINT(spec.Width),spec.Height,1,Pitch}};
        cmd->CopyTextureRegion(toTexture?&image:&buf,0,0,0,toTexture?&buf:&image,nullptr);
    };
    for(unsigned i=0;i<6;++i){
        bool src=i<2;
        tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        tex.Width=src?AW:W;tex.Height=src?AH:H;
        tex.Format=i%2?DXGI_FORMAT_R32G32_FLOAT:DXGI_FORMAT_R32_FLOAT;
        tex.Flags=src?D3D12_RESOURCE_FLAG_NONE:D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        TRY(make(images[i],D3D12_HEAP_TYPE_DEFAULT,tex,src?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
        if(src){
            copy(i,true);
            barrier(i,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
    }
    auto cpuDesc=heap->GetCPUDescriptorHandleForHeapStart();
    for(unsigned i=0;i<8;++i){
        if(i%4<2)d->CreateShaderResourceView(images[i%4].Get(),nullptr,cpuDesc);
        else d->CreateUnorderedAccessView(images[i<4?i:i-2].Get(),nullptr,nullptr,cpuDesc);
        cpuDesc.ptr+=stride;
    }
    Ref<ID3D12Fence> fence;
    TRY(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    VERIFY(event);
    eyes[1].x=0;
    VERIFY(prep.record(cmd.Get(),heap.Get(),stride,AW,AH,eyes)==E_INVALIDARG);
    eyes[1].x=14;
    VERIFY(prep.record(cmd.Get(),heap.Get(),stride,AW-2,AH,eyes)==E_INVALIDARG);
    eyes[1].packedUE(Curve::ueSignedSquare);
    VERIFY(prep.record(cmd.Get(),heap.Get(),stride,AW,AH,eyes)==E_INVALIDARG);
    eyes[1].curve=Curve::affine;eyes[1].scale[0]=4;eyes[1].scale[1]=-2;
    eyes[1].bias[0]=eyes[1].bias[1]=.5f;
    for(unsigned iteration=1;iteration<=4;++iteration){
        if(iteration>=2){
            TRY(alloc->Reset());TRY(cmd->Reset(alloc.Get(),nullptr));
            for(auto& eye:eyes){eye.encoding=Encoding::dense;eye.jitterCorrection[0]=1;}
            if(iteration>=3)for(auto& eye:eyes)eye.packedUE(iteration==3?Curve::ueLinear:Curve::ueSignedSquare);
            for(unsigned i=2;i<6;++i)barrier(i,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        TRY(prep.record(cmd.Get(),heap.Get(),stride,AW,AH,eyes));
        for(unsigned i=2;i<6;++i){
            barrier(i,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
            copy(i,false);
        }
        TRY(cmd->Close());
        ID3D12CommandList* lists[]={cmd.Get()};
        queue->ExecuteCommandLists(1,lists);
        TRY(queue->Signal(fence.Get(),iteration));
        TRY(fence->SetEventOnCompletion(iteration,event));
        VERIFY(WaitForSingleObject(event,10000)==WAIT_OBJECT_0&&fence->GetCompletedValue()==iteration);
        TRY(readback->Map(0,nullptr,reinterpret_cast<void**>(&cpu)));
        for(unsigned i=0;i<2;++i)for(unsigned y=0;y<H;++y){
            auto* z=reinterpret_cast<float*>(cpu+Block*2*i+y*Pitch);
            auto* v=reinterpret_cast<float*>(cpu+Block*(2*i+1)+y*Pitch);
            for(unsigned x=0;x<W;++x){
                VERIFY(z[x]==(i?.75f:.25f));
                float expected=x?(i?1.f:-1.f)+(iteration==2?1.f:0.f):
                    iteration==2?-1.f:(i?1.f:-1.f)*W*.25f;
                float expectedY=x?-.5f:iteration==2?1.f:0.f;
                if(iteration>=3&&x){
                    auto decode=[&](float v){
                        float t=(v-32767.f/65535.f)/.2495f;
                        return iteration==3?t:t*std::abs(t)*.5f;
                    };
                    expected=1.f-decode(i?.75f:.25f)*W*.5f;
                    expectedY=decode(.75f)*H*.5f;
                }
                VERIFY(std::abs(v[x*2]-expected)<.0001f);
                VERIFY(std::abs(v[x*2+1]-expectedY)<.0001f);
            }
        }
        readback->Unmap(0,&empty);
    }
    CloseHandle(event);
    std::puts("WARP OK: D3D12 shader, 4 stereo pairs, 792 depth and motion samples, padded crops, sparse reprojection and dense vectors");
}
