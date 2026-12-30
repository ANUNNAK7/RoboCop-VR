#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include "presenter.hpp"
#include <cstdio>
#include <cwchar>
using namespace rcvr::amd;
template<typename T>using Ref=Microsoft::WRL::ComPtr<T>;
#define TRY(e) do{auto result=(e);if(FAILED(result)){std::printf("HRESULT %08lx line %d\n",static_cast<unsigned long>(result),__LINE__);return 1;}}while(false)
#define VERIFY(e) do{if(!(e)){std::printf("check %d\n",__LINE__);return 2;}}while(false)

// Small controlled scene, no OpenXR, game process, hardware GPU or swap chain.
// Requires the hash-checked SDK runtime passed by tools/test_vendor_fi.ps1.
int wmain(int argc,wchar_t** argv){
    setbuf(stdout,nullptr);
    VERIFY(argc==2||argc==3);
    const bool rc=argc==3&&!std::wcscmp(argv[2],L"rc");
    const bool ub=argc==3&&!std::wcscmp(argv[2],L"ub");
    const bool full=rc||ub;
    const bool ten=full||(argc==3&&!std::wcscmp(argv[2],L"10"));
    VERIFY(argc==2||ten);
    std::printf("Stereo FI %u-bit\n",ten?10u:8u);
    Ref<IDXGIFactory4> factory;
    TRY(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    TRY(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    TRY(adapter->GetDesc1(&desc));
    VERIFY((desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&desc.VendorId==0x1414);
    Ref<ID3D12Device> d;
    TRY(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6};
    TRY(d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&sm,sizeof(sm)));
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 waves{};
    TRY(d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&waves,sizeof(waves)));
    std::printf("Microsoft WARP SM %x, waves %d (%u-%u)\n",int(sm.HighestShaderModel),waves.WaveOps,waves.WaveLaneCountMin,waves.WaveLaneCountMax);
    VERIFY(sm.HighestShaderModel>=D3D_SHADER_MODEL_6_2&&waves.WaveOps);
    HMODULE dll=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    VERIFY(dll);
    const unsigned W=full?2112:384,H=full?2376:256,P=W*H,bytes=P*4;
    const unsigned rw=rc?1409:W,rh=rc?1585:H,rx=rc?1412:W;
    const unsigned aw=rc?2824:2*W,ah=rc?1588:H;
    const unsigned pitch=(aw+63)&~63u;
    std::printf("render %ux%u in %ux%u rightX %u display %ux%u\n",rw,rh,aw,ah,rx,W,H);
    if(full){
        MEMORYSTATUSEX mem{};mem.dwLength=sizeof(mem);
        VERIFY(GlobalMemoryStatusEx(&mem)&&mem.ullAvailPhys>8192ull*1024*1024);
    }
    VERIFY(pitch*ah<=2*P);
    const DXGI_FORMAT rgba=ten?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr auto read=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    constexpr auto uav=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    StereoFI sdk;
    Config cfg{{W,H},{rw,rh},rgba,true,false,false};
    auto result=sdk.initialize(Api::fromTrustedModule(dll),d.Get(),cfg);
    std::printf("AMD FI init status=%u sdk=%u eye=%d\n",unsigned(result),unsigned(sdk.lastError()),sdk.failedEye());
    VERIFY(result==Status::ok);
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
    Ref<ID3D12Resource> images[3],upload,readback;
    auto make=[&](Ref<ID3D12Resource>& r,D3D12_HEAP_TYPE type,D3D12_RESOURCE_DESC tex,D3D12_RESOURCE_STATES state){
        D3D12_HEAP_PROPERTIES props{};
        props.Type=type;props.CreationNodeMask=props.VisibleNodeMask=1;
        return d->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&tex,state,nullptr,IID_PPV_ARGS(&r));
    };
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    tex.Width=bytes*8;tex.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    tex.Height=tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
    TRY(make(upload,D3D12_HEAP_TYPE_UPLOAD,tex,D3D12_RESOURCE_STATE_GENERIC_READ));
    tex.Width=bytes*2;
    TRY(make(readback,D3D12_HEAP_TYPE_READBACK,tex,D3D12_RESOURCE_STATE_COPY_DEST));
    tex.Width=2*W;tex.Height=H;
    tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    Pair pair{};
    rcvr::fg::Stage stage;
    TRY(stage.init(d.Get(),cfg));
    Ref<ID3D11Device> d11;
    TRY(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr));
    Ref<ID3D11Device5> host;
    TRY(d11.As(&host));
    Ref<ID3D11DeviceContext> dx;
    d11->GetImmediateContext(&dx);
    rcvr::fg::PublishedPair bridge;
    TRY(bridge.init(d.Get(),host.Get(),cfg));
    Ref<ID3D11Texture2D> check;
    D3D11_TEXTURE2D_DESC inspect{};
    inspect.Width=2*W;inspect.Height=H;inspect.Format=rgba;
    inspect.MipLevels=inspect.ArraySize=inspect.SampleDesc.Count=1;
    inspect.Usage=D3D11_USAGE_STAGING;inspect.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    TRY(d11->CreateTexture2D(&inspect,nullptr,&check));
    auto list=List::owned(cmd.Get(),d.Get());
    rcvr::fg::Atlas a{};
    a.hudless=a.verifiedMotion=true;
    a.unitsToMeters=1;a.deltaMs=27.7778f;
    const DXGI_FORMAT formats[]={rgba,DXGI_FORMAT_R32_FLOAT,full?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R32G32_FLOAT,rgba};
    Texture* targets[]={&a.color,&a.depth,&a.velocity};
    for(unsigned i=0;i<3;++i){
        tex.Format=formats[i];if(i){tex.Width=aw;tex.Height=ah;}
        auto state=i?read:D3D12_RESOURCE_STATE_COPY_SOURCE;
        TRY(make(images[i],D3D12_HEAP_TYPE_DEFAULT,tex,state));
        *targets[i]=Texture::owned(images[i].Get(),d.Get(),state);
    }
    for(unsigned i=0;i<2;++i){
        auto& p=a.regions[i];auto& cam=a.cameras[i];
        p.x=i*rx;p.width=rw;p.height=rh;
        p.encoding=rcvr::fg::Encoding::dense;
        p.scale[0]=p.scale[1]=1;
        if(full){
            // Deliberately synthetic mapping, not a claim about UE's codec.
            p.encoding=rcvr::fg::Encoding::sparseZero;
            p.scale[0]=p.scale[1]=65535.f/1024.f;p.bias[0]=p.bias[1]=32768.f/65535.f;
            for(unsigned k=0;k<4;++k)cam.clipToPrevious[k][k]=p.clipToPrevious[k][k]=1.f;
        }
        cam.fovRadians=1.5f;cam.nearPlane=.1f;cam.farPlane=1000.f;
    }
    auto transfer=[&](unsigned eye,unsigned slot){
        const bool toTexture=slot!=3;
        const auto initial=toTexture?targets[slot]->state:uav;
        auto* resource=toTexture?images[slot].Get():pair.eyes[eye].output.resource;
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={resource,0,initial,toTexture?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_COPY_SOURCE};
        cmd->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION buf{},image{};
        image.pResource=resource;
        buf.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        buf.pResource=toTexture?upload.Get():readback.Get();
        unsigned width=slot==0?2*W:slot==3?W:aw;
        unsigned height=slot==1||slot==2?ah:H;
        unsigned row=(slot==1||slot==2?pitch:width)*(slot==2?8u:4u);
        buf.PlacedFootprint={bytes*(toTexture?slot*2:eye),{formats[slot],width,height,1,row}};
        cmd->CopyTextureRegion(toTexture?&image:&buf,0,0,0,toTexture?&buf:&image,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        cmd->ResourceBarrier(1,&b);
    };
    unsigned matched=0;
    for(unsigned frame=1;frame<=6;++frame){
        if(frame>1){TRY(alloc->Reset());TRY(cmd->Reset(alloc.Get(),nullptr));}
        D3D12_RANGE empty{0,0};
        unsigned* cpu=nullptr;
        TRY(upload->Map(0,&empty,reinterpret_cast<void**>(&cpu)));
        // A 64 pixel wide object moves right in L and left in R, over a
        // static low-contrast grid. Reversed depth and exact pixel vectors.
        for(unsigned eye=0;eye<2;++eye){
            a.cameraStamp[eye]={1,frame};
            auto* color=cpu;
            auto* z=reinterpret_cast<float*>(color+2*P);
            auto* mv=z+2*P;
            unsigned left=eye?W-128-frame*12:64+frame*12;
            for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
                auto i=y*2*W+x+eye*W;
                bool moving=x>=left&&x<left+64&&y>=48&&y<208;
                color[i]=moving?(eye?0xff20f020:0xff2020f0):(0xff101010u+((((x^y)>>4)&1u)*0x080808u));
                if(ten){
                    unsigned c=color[i];
                    color[i]=0xc0000000u|((c&255u)<<2)|(((c>>8)&255u)<<12)|(((c>>16)&255u)<<22);
                }
            }
            for(unsigned y=0;y<rh;++y)for(unsigned x=0;x<rw;++x){
                auto i=y*pitch+x+rx*eye;
                auto px=(x+.5f)*W/rw,py=(y+.5f)*H/rh;
                bool moving=px>=left&&px<left+64&&py>=48&&py<208;
                z[i]=moving?.85f:.2f;
                if(full){
                    auto* packed=reinterpret_cast<unsigned short*>(mv+i*2);
                    packed[0]=moving?static_cast<unsigned short>(32768+std::lround((eye?12.f:-12.f)*rw/W*1024.f)):0;
                    packed[1]=moving?32768:0;
                    packed[2]=packed[3]=0;
                    continue;
                }
                mv[i*2]=moving?(eye?12.f:-12.f):0.f;mv[i*2+1]=0.f;
            }

        }
        upload->Unmap(0,nullptr);
        for(unsigned slot=0;slot<3;++slot)transfer(0,slot);
        for(auto& stamp:a.stamps)stamp={1,frame};
        if(frame==1){
            auto bad=a;
            bad.stamps[1].source++;
            VERIFY(stage.record(bad,list,0,1,pair)==E_INVALIDARG);
            bad=a;bad.verifiedMotion=false;
            VERIFY(stage.record(bad,list,0,1,pair)==E_INVALIDARG);
            bad=a;bad.cameraStamp[1].generation++;
            VERIFY(stage.record(bad,list,0,1,pair)==E_INVALIDARG);
        }
        TRY(stage.record(a,list,frame-1,frame,pair));
        Pair busy{};
        VERIFY(stage.record(a,list,frame-1,frame+1,busy)==E_PENDING);
        auto status=sdk.record(pair,frame-1,frame);
        std::printf("frame %u status=%u sdk=%u eye=%d\n",frame,unsigned(status),unsigned(sdk.lastError()),sdk.failedEye());
        VERIFY(status==(frame==1?Status::recordedWarmup:Status::recordedPair));
        for(unsigned eye=0;eye<2;++eye)transfer(eye,3);
        auto tag=a.stamps[0];
        if(frame==1)VERIFY(bridge.record(tag,pair)==E_INVALIDARG);
        else{
            for(unsigned poll=0;!bridge.reusable()&&poll<200;++poll)Sleep(1);
            TRY(bridge.record(tag,pair));
        }
        TRY(cmd->Close());
        ID3D12CommandList* lists[]={cmd.Get()};
        queue->ExecuteCommandLists(1,lists);
        if(frame>1)TRY(bridge.submitted(queue.Get()));
        TRY(queue->Signal(fence.Get(),frame));
        TRY(fence->SetEventOnCompletion(frame,event));
        VERIFY(WaitForSingleObject(event,30000)==WAIT_OBJECT_0&&fence->GetCompletedValue()==frame);
        if(frame==1){VERIFY(!sdk.ready(frame,frame));continue;}
        VERIFY(sdk.ready(frame,frame));
        VERIFY(!bridge.acquire(tag,false)&&!bridge.acquire({tag.generation,frame+1},true));
        auto* packed=bridge.acquire(tag,sdk.ready(frame,frame));
        VERIFY(packed&&!bridge.acquire(tag,true));
        dx->CopyResource(check.Get(),packed);
        TRY(bridge.finish());
        D3D11_MAPPED_SUBRESOURCE out{};
        TRY(dx->Map(check.Get(),0,D3D11_MAP_READ,0,&out));
        TRY(readback->Map(0,nullptr,reinterpret_cast<void**>(&cpu)));
        for(unsigned i=0;i<2;++i)for(unsigned row=0;row<H;++row){
            auto* dst=static_cast<unsigned char*>(out.pData)+out.RowPitch*row+W*4*i;
            VERIFY(!std::memcmp(dst,cpu+P*i+W*row,W*4));
        }
        dx->Unmap(check.Get(),0);
        bool both=true;
        for(unsigned eye=0;eye<2;++eye){
            unsigned count=0,xsum=0,cross=0;
            for(unsigned y=80;y<176;++y)for(unsigned x=0;x<W;++x){
                unsigned pixel=cpu[P*eye+y*W+x];
                unsigned shift=ten?10:8,offset=ten?2:0;
                unsigned channel=(pixel>>(offset+shift*eye))&255,other=(pixel>>(offset+shift*(1-eye)))&255;
                if(channel>120){++count;xsum+=x;}
                if(other>120)++cross;
            }
            float center=count?float(xsum)/count:-1.f;
            float expected=(eye?W-128-frame*12:64+frame*12)+31.5f+(eye?6.f:-6.f);
            std::printf("  %c center=%.2f midpoint=%.2f N=%u cross=%u\n",eye?'R':'L',center,expected,count,cross);
            both=both&&count>5000&&count<7300&&!cross&&std::abs(center-expected)<3.f;
        }
        readback->Unmap(0,&empty);
        if(both)++matched;
    }
    CloseHandle(event);
    VERIFY(sdk.shutdown(6)==Status::ok);
    FreeLibrary(dll);
    std::printf("D3D12 -> D3D11 exact pixel match, AMD FI stereo midpoints %u/5\n",matched);
    VERIFY(matched==5);
    return 0;
}
