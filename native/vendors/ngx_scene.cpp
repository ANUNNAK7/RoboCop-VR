#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_4.h>
#include <cstdio>
#include <cwchar>
#include "nvidia/job.hpp"

// Standalone, explicitly selected test. No swapchain, game, XR runtime,
// injection, device fallback, tuning, registry changes or altered driver limits.
// This GUID belongs to our own small CUSTOM D3D12 test renderer.
namespace nv=rcvr::nvidia;
namespace fg=rcvr::fg;
namespace amd=rcvr::amd;
template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
#define TRY(e) do{auto result=(e);if(FAILED(result)){std::printf("HRESULT %08lx line %d\n",static_cast<unsigned long>(result),__LINE__);return 1;}}while(false)
#define VERIFY(e) do{if(!(e)){std::printf("check %d\n",__LINE__);return 2;}}while(false)

int wmain(int argc,wchar_t** argv){
    setbuf(stdout,nullptr);
    if(argc!=5||std::wcscmp(argv[1],L"--one-rtx5080-test"))return 64;
    HMODULE dll=LoadLibraryExW(argv[2],nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    VERIFY(dll);
    auto symbol=GetProcAddress(dll,"rcvrDlssgGetApiV1");
    nv::GetApiV1 query{};
    std::memcpy(&query,&symbol,sizeof query);
    VERIFY(query);
    auto* api=query();
    VERIFY(nv::compatible(api));
    Ref<IDXGIFactory4> factory;
    TRY(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    for(UINT i=0;i<32;++i){
        Ref<IDXGIAdapter1> candidate;
        if(FAILED(factory->EnumAdapters1(i,&candidate)))break;
        DXGI_ADAPTER_DESC1 desc{};
        TRY(candidate->GetDesc1(&desc));
        if(desc.VendorId==0x10de&&!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&
           std::wcscmp(desc.Description,L"NVIDIA GeForce RTX 5080")==0){
            VERIFY(!adapter);adapter=candidate;
        }
    }
    VERIFY(adapter);
    std::puts("RTX 5080 selected, dedicated 1280x720 per-eye fixture");
    Ref<ID3D12Device> d;
    TRY(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&d)));
    Ref<ID3D11Device> d11;
    TRY(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr));
    Ref<ID3D11Device5> host;
    TRY(d11.As(&host));
    Ref<ID3D11DeviceContext> dx;
    d11->GetImmediateContext(&dx);
    D3D12_COMMAND_QUEUE_DESC qd{};
    Ref<ID3D12CommandQueue> queue;
    TRY(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
    Ref<ID3D12CommandAllocator> alloc;
    TRY(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;
    TRY(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    Ref<ID3D12Fence> fence;
    TRY(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    VERIFY(event);
    auto completed=[&](uint64_t n){
        return SUCCEEDED(fence->SetEventOnCompletion(n,event))&&
            WaitForSingleObject(event,8000)==WAIT_OBJECT_0&&fence->GetCompletedValue()==n;
    };
    constexpr unsigned W=1280,H=720,P=W*H,bytes=P*4;
    constexpr DXGI_FORMAT fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    amd::Config cfg{{W,H},{W,H},fmt,true,true,false};
    fg::Stage stage;
    TRY(stage.init(d.Get(),cfg));
    fg::PublishedPair bridge;
    TRY(bridge.init(d.Get(),host.Get(),cfg));
    Ref<ID3D11Texture2D> check;
    D3D11_TEXTURE2D_DESC inspect{};
    inspect.Width=2*W;inspect.Height=H;inspect.Format=fmt;
    inspect.MipLevels=inspect.ArraySize=inspect.SampleDesc.Count=1;
    inspect.Usage=D3D11_USAGE_STAGING;inspect.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    TRY(d11->CreateTexture2D(&inspect,nullptr,&check));
    Ref<ID3D12Resource> images[3],upload;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_UPLOAD;heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    tex.Width=bytes*8;tex.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    tex.Height=tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
    TRY(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)));
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    tex.Width=2*W;tex.Height=H;
    tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    fg::Atlas a{};
    a.hudless=a.verifiedMotion=true;
    a.unitsToMeters=1;a.deltaMs=27.7778f;
    const DXGI_FORMAT formats[]={fmt,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32G32_FLOAT};
    amd::Texture* targets[]={&a.color,&a.depth,&a.velocity};
    for(unsigned i=0;i<3;++i){
        tex.Format=formats[i];
        auto state=i?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE;
        TRY(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,state,nullptr,IID_PPV_ARGS(&images[i])));
        *targets[i]=amd::Texture::owned(images[i].Get(),d.Get(),state);
    }
    for(unsigned eye=0;eye<2;++eye){
        auto& p=a.regions[eye];auto& c=a.cameras[eye];
        p.x=eye*W;p.width=W;p.height=H;
        p.encoding=fg::Encoding::dense;p.scale[0]=p.scale[1]=1;
        c.nearPlane=.1f;c.farPlane=1000.f;
        c.fovRadians=1.57079633f;c.aspect=float(W)/H;
        c.position[0]=eye?.032f:-.032f;
        c.up[1]=c.forward[2]=c.right[0]=1.f;
        c.viewToClip[0][0]=1.f/c.aspect;c.viewToClip[1][1]=c.viewToClip[2][3]=1;
        c.viewToClip[3][2]=c.nearPlane;
        c.clipToView[0][0]=c.aspect;c.clipToView[1][1]=c.clipToView[3][2]=1;
        c.clipToView[2][3]=1/c.nearPlane;
        for(int j=0;j!=4;++j)c.clipToPrevious[j][j]=c.previousToClip[j][j]=1;
    }
    auto list=amd::List::owned(cmd.Get(),d.Get());
    nv::Config config{d.Get(),"eed0b47d-f3cb-4ec0-beb8-ce2a89222f2a","0.9.18-fg-lab",argv[3],argv[4],
        W,H,W,H,fmt,false,true};
    nv::StereoFg* owner=nullptr;
    nv::Result init{};
    std::puts("Checking NGX capability and creating independent contexts");
    api->open(&config,cmd.Get(),&owner,&init);
    std::printf("open status=%u ngx=%08x eye=%d\n",unsigned(init.status),init.ngxCode,init.eye);
    if(init.status!=nv::Status::ok||!owner){
        cmd.Reset();alloc.Reset();
        if(owner)api->closeAfterGpuIdle(owner,&init);
        CloseHandle(event);
        return 3;
    }
    TRY(cmd->Close());
    ID3D12CommandList* lists[]={cmd.Get()};
    queue->ExecuteCommandLists(1,lists);TRY(queue->Signal(fence.Get(),1));
    VERIFY(completed(1));
    nv::StereoJob job;
    TRY(job.init(d.Get(),queue.Get(),fence.Get(),api,owner,&bridge));
    unsigned accepted=0,matched=0;
    for(unsigned frame=1;frame<=6;++frame){
        for(unsigned tries=0;!job.reusable()&&tries<300;++tries)Sleep(1);
        VERIFY(job.reusable());
        TRY(alloc->Reset());TRY(cmd->Reset(alloc.Get(),nullptr));
        auto fill=[&]()->HRESULT{
            D3D12_RANGE empty{0,0};
            unsigned* color=nullptr;
            auto hr=upload->Map(0,&empty,reinterpret_cast<void**>(&color));
            if(FAILED(hr))return hr;
            auto* z=reinterpret_cast<float*>(color+2*P);
            auto* mv=z+2*P;
            for(unsigned eye=0;eye<2;++eye){
                a.cameraStamp[eye]={1,frame};
                auto left=eye?W-288-frame*16:128+frame*16;
                for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
                    auto i=y*2*W+x+eye*W;
                    bool moving=x>=left&&x<left+160&&y>=160&&y<560;
                    color[i]=moving?(eye?0xff20f020:0xff2020f0):(0xff101010u+((((x^y)>>4)&1u)*0x101010u));
                    z[i]=moving?.05f:.01f;
                    mv[i*2]=moving?(eye?16.f:-16.f):0.f;mv[i*2+1]=0.f;
                }
            }
            upload->Unmap(0,nullptr);
            return S_OK;
        };
        TRY(fill());
        for(unsigned i=0;i<3;++i){
            a.stamps[i]={1,frame};
            D3D12_RESOURCE_BARRIER b{};
            b.Transition={images[i].Get(),0,targets[i]->state,D3D12_RESOURCE_STATE_COPY_DEST};
            cmd->ResourceBarrier(1,&b);
            D3D12_TEXTURE_COPY_LOCATION src{},dst{};
            src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.pResource=upload.Get();dst.pResource=images[i].Get();
            src.PlacedFootprint={bytes*i*2,{formats[i],2*W,H,1,W*(i==2?16u:8u)}};
            cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
            std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
            cmd->ResourceBarrier(1,&b);
        }
        amd::Pair pair{};
        TRY(stage.record(a,list,frame,frame+1,pair));
        auto recorded=job.record(pair,a,frame+1);
        auto ticket=job.ticket();
        std::printf("frame=%u status=%u ngx=%08x eye=%d\n",frame,unsigned(ticket.status),ticket.ngxCode,ticket.eye);
        if(FAILED(recorded)){
            cmd.Reset();alloc.Reset();
            api->closeAfterGpuIdle(owner,&init);
            return 4;
        }
        TRY(cmd->Close());queue->ExecuteCommandLists(1,lists);
        TRY(job.submitted());
        VERIFY(completed(frame+1));
        ID3D11Texture2D* packed=nullptr;
        HRESULT hr=E_PENDING;
        for(unsigned i=0;i<100&&hr==E_PENDING;++i){
            hr=job.poll(a.stamps[0],packed);
            if(hr==E_PENDING)Sleep(1);
        }
        if(hr==S_FALSE){std::puts("warmup or GPU veto");continue;}
        VERIFY(hr==S_OK&&packed);
        ++accepted;
        dx->CopyResource(check.Get(),packed);TRY(job.finish());
        D3D11_MAPPED_SUBRESOURCE out{};
        TRY(dx->Map(check.Get(),0,D3D11_MAP_READ,0,&out));
        bool both=true;
        for(unsigned eye=0;eye<2;++eye){
            unsigned count=0,xsum=0,cross=0;
            for(unsigned y=240;y<480;++y){
                auto* line=reinterpret_cast<unsigned*>(static_cast<unsigned char*>(out.pData)+out.RowPitch*y);
                for(unsigned x=0;x<W;++x){
                    auto pixel=line[W*eye+x];
                    auto primary=(pixel>>(eye*8))&255,other=(pixel>>((1-eye)*8))&255;
                    if(primary>120){++count;xsum+=x;}
                    if(other>120)++cross;
                }
            }
            float center=count?float(xsum)/count:-1.f;
            float expected=(eye?W-288-frame*16:128+frame*16)+79.5f+(eye?8.f:-8.f);
            std::printf("  %c center=%.2f midpoint=%.2f N=%u cross=%u\n",eye?'R':'L',center,expected,count,cross);
            both=both&&count>32000&&count<44800&&!cross&&std::abs(center-expected)<4.f;
        }
        dx->Unmap(check.Get(),0);
        if(both)++matched;
    }
    api->closeAfterGpuIdle(owner,&init);
    CloseHandle(event);
    VERIFY(init.status==nv::Status::ok);
    std::printf("DLSS-G accepted=%u matched=%u of 5\n",accepted,matched);
    return matched==5?0:5;
}
