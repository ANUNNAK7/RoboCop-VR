// Production provider, real shared D3D12 resources on Microsoft WARP only.
// No headset, installed game or hardware adapter. Optional captures replace
// synthetic Z and velocity, never the deliberately synthetic color receipt.
#include "../../host/common.hpp"
#ifdef _MSC_VER
#include <d3d12.h>
#undef small // Windows RPC typedef macro collides with the host's viewport name.
#endif
#include "../../host/session.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef RCVR_XR_OFFLINE_FIXTURE
#error This test must exercise the production entry point.
#endif

namespace {
template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
namespace ps=host::familyPasses;
namespace cv=rcvr::fg::metadata::coverage;
using host::VendorScene;
using host::FamilyPlaneProvider;
using host::VendorPacket;
[[noreturn]] void failure(int line,const char* expression,HRESULT hr=E_FAIL){
    std::fprintf(stderr,"Provider WARP test failed line=%d hr=%08lx expr=%s\n",line,(unsigned long)hr,expression);
    std::exit(1);
}
#define REQUIRE(expr) do{if(!(expr))failure(__LINE__,#expr);}while(false)
#define OK(expr) do{const auto hr_=(expr);if(hr_!=S_OK)failure(__LINE__,#expr,hr_);}while(false)
template<class F> void eventually(F ready){
    const auto stop=GetTickCount64()+10000;
    while(!ready()){REQUIRE(GetTickCount64()<stop);Sleep(1);}
}
enum class Pattern{good,empty,late,real};
struct Harness {
    Ref<ID3D12Device> d;
    Ref<ID3D12CommandQueue> producer,consumer;
    Ref<ID3D12Fence> produced,returned,gate,colorReady;
    Ref<ID3D12CommandAllocator> alloc;
    Ref<ID3D12GraphicsCommandList> list;
    Ref<ID3D12Resource> depth,motion,color;
    FamilyPlaneProvider inbox;
    ps::Candidate scene{};
    rcvr::amd::Config config{};
    uint64_t ordinal{};
    bool ub{};
    Ref<ID3D12Resource> texture(UINT w,UINT h,DXGI_FORMAT fmt,bool share){
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=w;desc.Height=h;
        desc.Format=fmt;desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Ref<ID3D12Resource> result;
        OK(d->CreateCommittedResource(&heap,share?D3D12_HEAP_FLAG_SHARED:D3D12_HEAP_FLAG_NONE,
            &desc,share?rcvr::readout::planes::read:D3D12_RESOURCE_STATE_COPY_SOURCE,nullptr,IID_PPV_ARGS(&result)));
        return result;
    }
    explicit Harness(bool dlc
#ifdef RCVR_COLOR_FULL_RTX
        , IDXGIAdapter1* testedAdapter=nullptr
#endif
    ):ub(dlc){
        Ref<IDXGIFactory4> factory;
        OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        Ref<IDXGIAdapter1> adapter;
#ifdef RCVR_COLOR_FULL_RTX
        if(testedAdapter){
            adapter=testedAdapter;
            DXGI_ADAPTER_DESC1 desc{};OK(adapter->GetDesc1(&desc));
            REQUIRE(desc.VendorId==0x10de&&!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&
                    !std::wcscmp(desc.Description,L"NVIDIA GeForce RTX 5080"));
            OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&d)));
        }else
#endif
        {
        OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
        DXGI_ADAPTER_DESC1 desc{};OK(adapter->GetDesc1(&desc));
        REQUIRE(desc.VendorId==0x1414&&(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE));
        OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
        }
        D3D12_COMMAND_QUEUE_DESC queue{};
        OK(d->CreateCommandQueue(&queue,IID_PPV_ARGS(&producer)));
        OK(d->CreateCommandQueue(&queue,IID_PPV_ARGS(&consumer)));
        OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
        OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&list)));
        OK(list->Close());
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&produced)));
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&returned)));
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)));
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&colorReady)));
        scene=ub?ps::Candidate{236,225,237,2112,2112,2376,4224,2376,ps::Layout::separateVelocity}:
                 ps::Candidate{182,191,187,1412,1409,1585,2824,1588,ps::Layout::sixTargets};
        config={{2112,2376},{scene.width,scene.height},DXGI_FORMAT_R8G8B8A8_UNORM,true,true,false};
        color=texture(4224,2376,config.colorFormat,false);
        depth=texture(scene.atlasWidth,scene.atlasHeight,DXGI_FORMAT_R32_FLOAT,true);
        motion=texture(scene.atlasWidth,scene.atlasHeight,DXGI_FORMAT_R16G16B16A16_UNORM,true);
        open(true);
    }
    void open(bool testQueue){
        rcvr::readout::PlaneHandles h{};
        OK(d->CreateSharedHandle(depth.Get(),nullptr,GENERIC_ALL,nullptr,&h.depth));
        OK(d->CreateSharedHandle(motion.Get(),nullptr,GENERIC_ALL,nullptr,&h.velocity));
        OK(d->CreateSharedHandle(produced.Get(),nullptr,GENERIC_ALL,nullptr,&h.produced));
        OK(d->CreateSharedHandle(returned.Get(),nullptr,GENERIC_ALL,nullptr,&h.returned));
        h.width=scene.atlasWidth;h.height=scene.atlasHeight;h.adapter=d->GetAdapterLuid();
        if(testQueue){
            Ref<ID3D12CommandQueue> copy;
            D3D12_COMMAND_QUEUE_DESC q{};q.Type=D3D12_COMMAND_LIST_TYPE_COPY;
            OK(d->CreateCommandQueue(&q,IID_PPV_ARGS(&copy)));
            REQUIRE(inbox.open(d.Get(),7,h,copy.Get())==E_INVALIDARG);
            OK(inbox.open(d.Get(),7,h,consumer.Get()));
        }else OK(inbox.open(d.Get(),7,h));
        h.close();
    }
    void upload(bool isDepth,Pattern pattern,const std::wstring& file,Ref<ID3D12Resource>& staging){
        auto* target=isDepth?depth.Get():motion.Get();
        auto desc=target->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        d->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,nullptr);
        const auto pitch=layout.Footprint.RowPitch;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=uint64_t(pitch)*scene.atlasHeight;desc.Height=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Format=DXGI_FORMAT_UNKNOWN;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                                      nullptr,IID_PPV_ARGS(&staging)));
        void* mapped{};D3D12_RANGE empty{0,0};
        OK(staging->Map(0,&empty,&mapped));auto* data=static_cast<uint8_t*>(mapped);
        if(pattern==Pattern::real){
            auto* in=_wfopen(file.c_str(),L"rb");REQUIRE(in);
            REQUIRE(!std::fseek(in,0,SEEK_END));
            const auto bytes=std::ftell(in);const auto row=bytes/long(scene.atlasHeight);
            const auto used=scene.atlasWidth*(isDepth?4u:8u);
            REQUIRE(row>=long(used)&&row<=long(used+512)&&row*long(scene.atlasHeight)==bytes);
            for(unsigned y=0;y<scene.atlasHeight;++y){
                REQUIRE(!std::fseek(in,row*long(y),SEEK_SET));
                REQUIRE(std::fread(data+pitch*y,1,used,in)==used);
            }
            REQUIRE(!std::fclose(in));
        }else{
            std::memset(data,0xff,size_t(desc.Width)); // poison atlas padding
            for(unsigned i=0;i<2;++i)for(unsigned y=0;y<scene.height;++y){
                for(unsigned x=0;x<scene.width;++x){
                    const auto col=i*scene.x+x;
                    const bool moving=pattern!=Pattern::empty&&x>scene.width/2&&x<scene.width*2/3;
                    if(isDepth){
                        const bool visible=pattern!=Pattern::empty&&(pattern!=Pattern::late||!i||moving);
                        const float z=visible?(i?.21f:.23f):0.f;
                        std::memcpy(data+y*pitch+col*4,&z,4);
                    }else{
                        const uint64_t v=moving?0x7fff8222ull:0ull;
                        std::memcpy(data+y*pitch+col*8,&v,8);
                    }
                }
            }
        }
        staging->Unmap(0,nullptr);
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={target,0,rcvr::readout::planes::read,D3D12_RESOURCE_STATE_COPY_DEST};
        list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION to{},from{};
        to.pResource=target;from.pResource=staging.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint=layout;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        list->ResourceBarrier(1,&b);
    }
    VendorScene next(Pattern pattern=Pattern::good,const std::wstring& prefix={},unsigned sample=0){
        REQUIRE(returned->GetCompletedValue()==ordinal);
        OK(alloc->Reset());OK(list->Reset(alloc.Get(),nullptr));
        Ref<ID3D12Resource> staging[2];
        const auto suffix=std::to_wstring(sample)+L".raw";
        upload(true,pattern,prefix+L"zlast"+suffix,staging[0]);
        upload(false,pattern,prefix+(ub?L"mvbase":L"mv")+suffix,staging[1]);
        OK(list->Close());ID3D12CommandList* lists[]{list.Get()};
        producer->ExecuteCommandLists(1,lists);
        OK(producer->Signal(produced.Get(),++ordinal));
        eventually([&]{return produced->GetCompletedValue()==ordinal;});
        OK(colorReady->Signal(ordinal));
        VendorScene s{};
        s.frame={1,3,7,ordinal,36+sample};
        auto& p=s.passes;p.queue=19;p.reset=ordinal==1;p.scene=scene;
        p.z={s.frame,1,scene.depth,3,16,96};
        p.mv={s.frame,2,scene.motion,4,4,ub?8u:64u};
        p.rgb={s.frame,3,scene.color,5,4,ub?64u:192u};
        auto receipt=[&](const ps::Ticket& t){return ps::Receipt{t,19,7,ordinal,300,404+sample,3,true,false};};
        s.z=receipt(p.z);s.mv=receipt(p.mv);s.rgb=receipt(p.rgb);
        s.z.eyes=s.mv.eyes=0; // the consumer must measure both
        s.verifiedMotion=true;s.deltaMs=16;
        s.pose.stamp={7,ordinal};s.pose.renderedSeq=300;
        s.color.stamp=s.pose.stamp;s.color.sequence=300;s.color.sceneFrame=s.views.sceneFrame=404+sample;
        s.color.eyes=3;s.color.hudless=true;
        s.color.image=rcvr::amd::Texture::owned(color.Get(),d.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE);
        for(unsigned i=0;i<2;++i){
            s.views.stamps[i]=s.pose.stamp;s.views.poseSequence[i]=300;
            auto& v=s.views.eyes[i];v.frame=404+sample;v.region={scene.x*i,0,scene.width,scene.height};
            auto& m=v.projectionNoAA.v;
            m[0][0]=m[1][1]=m[2][3]=1;m[3][2]=.85f;
            v.projection=v.projectionNoAA;
            for(int k=0;k<4;++k)v.toPrevious.v[k][k]=1;
            v.toPreviousAA=v.toPrevious;
        }
        rcvr::fg::metadata::CameraPair capture{};
        const uint64_t submitted[]={19,19};
        REQUIRE(rcvr::fg::metadata::capturePair(p,s.frame,s.views.eyes,submitted,3,false,capture));
        REQUIRE(s.bindCameras(capture));
        return s;
    }
    HRESULT offer(const VendorScene& s){return inbox.offerScene(s,config,colorReady.Get(),ordinal);}
    void stall(){OK(consumer->Wait(gate.Get(),ordinal));}
    void resume(){OK(gate->Signal(ordinal));}
    void finish(bool good){
        HRESULT hr=E_PENDING;
        eventually([&]{hr=inbox.pollCoverage();return hr!=E_PENDING;});
        REQUIRE(hr==(good?S_OK:S_FALSE)&&!inbox.coveragePending()&&!inbox.failed());
    }
    void consume(const VendorScene& s){
        VendorPacket pkt{};
        eventually([&]{return inbox.acquire(pkt);});
        REQUIRE(pkt.camera.stamp.matches(s.pose.stamp)&&pkt.completedValue==ordinal);
        REQUIRE(pkt.fence&&pkt.atlas.depth.resource&&pkt.atlas.velocity.resource);
        REQUIRE(pkt.atlas.color.resource==color.Get()&&pkt.atlas.hudless&&pkt.atlas.verifiedMotion);
        const auto report=inbox.lastCoverage();
        REQUIRE(report.frame.same(s.frame)&&report.reason==cv::Reason::clear&&report.depthEyes==3&&report.motionEyes==3);
        REQUIRE(returned->GetCompletedValue()==ordinal-1);
        REQUIRE(inbox.skip(ordinal)==E_PENDING&&inbox.close()==E_PENDING);
        REQUIRE(!inbox.acquire(pkt)&&!pkt.fence&&offer(s)==E_PENDING);
        inbox.release(s.pose.stamp);
        REQUIRE(inbox.retiredSource()==ordinal&&returned->GetCompletedValue()==ordinal);
        REQUIRE(!inbox.acquire(pkt)&&offer(s)==E_INVALIDARG&&!inbox.failed());
        std::printf("WARP %s source=%llu depth=%u/%u mv=%u/%u returned once\n",ub?"UB":"RC",
            (unsigned long long)ordinal,report.counts.depth[0],report.counts.depth[1],
            report.counts.motion[0],report.counts.motion[1]);
    }
    void exercise(){
        auto s=next();
        auto bad=s;bad.mv.complete=false;REQUIRE(offer(bad)==E_PENDING);
        bad=s;bad.rgb.eyes=0;REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.z.eyes=1;REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.views.poseSequence[1]--;REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.views.eyes[1].region.x++;REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.passes.scene.x++;REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.color.sceneFrame++;REQUIRE(offer(bad)==E_INVALIDARG);
        auto wrong=config;wrong.motionIncludesJitter=true;
        REQUIRE(inbox.offerScene(s,wrong,colorReady.Get(),ordinal)==E_INVALIDARG);
        REQUIRE(inbox.offerScene(s,config,colorReady.Get(),ordinal+1)==E_PENDING);
        REQUIRE(!inbox.coveragePending()&&!returned->GetCompletedValue());
        stall();OK(offer(s));
        auto snapshot=s;
        s.passes.z.frame.source+=256;s.color={};s.views={}; // immutable copy
        VendorPacket pkt{};
        REQUIRE(!inbox.acquire(pkt)&&inbox.coveragePending()&&inbox.pollCoverage()==E_PENDING);
        REQUIRE(offer(snapshot)==E_PENDING&&inbox.skip(ordinal+1)==E_INVALIDARG);
        REQUIRE(returned->GetCompletedValue()==ordinal-1);
        resume();consume(snapshot);
        for(auto pattern:{Pattern::empty,Pattern::late}){
            s=next(pattern);
            // A forged clear receipt must never authorize empty or partial Z.
            s.z.eyes=s.mv.eyes=3;s.coverage.frame=s.frame;
            auto& c=s.coverage.counts;
            c.depth[0]=c.depth[1]=5000;c.motion[0]=c.motion[1]=600;
            c.background[0]=c.background[1]=4400;c.differentDepth=225;
            s.coverage.reason=cv::evaluate(s.coverage);
            REQUIRE(s.coverage.reason==cv::Reason::clear);
            OK(offer(s));finish(false);
            REQUIRE(!inbox.acquire(pkt)&&returned->GetCompletedValue()==ordinal);
            REQUIRE(inbox.lastCoverage().reason==(pattern==Pattern::empty?cv::Reason::emptyDepth:cv::Reason::partialDepth));
        }
        s=next();stall();OK(offer(s));REQUIRE(inbox.skip(ordinal)==E_PENDING);
        REQUIRE(!inbox.acquire(pkt)&&returned->GetCompletedValue()==ordinal-1);
        resume();finish(false);REQUIRE(!inbox.acquire(pkt)&&returned->GetCompletedValue()==ordinal);
        s=next();stall();OK(offer(s));REQUIRE(inbox.close()==E_PENDING);
        REQUIRE(returned->GetCompletedValue()==ordinal-1);
        resume();eventually([&]{return inbox.close()==S_OK;});
        REQUIRE(returned->GetCompletedValue()==ordinal);
        open(false);s=next();OK(offer(s));finish(true);consume(s);OK(inbox.close());
    }
    void replay(const std::wstring& dir){
        for(unsigned i=0;i<2;++i){
            auto s=next(Pattern::real,dir+(ub?L"\\ub-":L"\\rc-"),i);
            OK(offer(s));consume(s);
        }
        OK(inbox.close());
    }
};
}
int wmain(int argc,wchar_t** argv){
    REQUIRE(argc==1||argc==3);
    std::puts("Microsoft WARP only, production FamilyPlaneProvider, simulated receipts and color");
    Harness(false).exercise();
    if(argc==3){Harness(false).replay(argv[1]);Harness(true).replay(argv[2]);}
    std::puts("PASS single shared lease, no premature release, forged masks rejected, cancellation drained");
    return 0;
}
