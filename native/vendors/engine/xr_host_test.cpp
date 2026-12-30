// End-to-end test of the actual AMD provider and production host presentation.
// Only the OpenXR runtime is replaced. Both Direct3D devices use EnumWarpAdapter.
#define RCVR_XR_OFFLINE_FIXTURE
#include "../../host/selftest.hpp"
#include "../../host/session.hpp"
// Reuse the exact moving-object atlas, software producer and wait policy from
// the runtime test without changing that test's entry point or testing NGX.
#define wmain rcvr_runtime_fixture_entry
#include "runtime_test.cpp"
#undef wmain

namespace {
using host::tests::Pixels;
constexpr XrDuration interval = 13888889;
constexpr XrTime zero = 5000000000ll;
[[noreturn]] void stopAt(int line) {
    std::fprintf(stderr,"XR fixture failed at line %d\n",line);
    std::exit(1);
}
#define REQUIRE(expr) do { if (!(expr)) stopAt(__LINE__); } while (false)

// Read the original D3D12 color atlas twice. Both reads use its declared
// COPY_SOURCE state, a separate fence and the producer's own idle allocator.
int snapshot(Producer& p,Pixels& result) {
    Ref<ID3D12Fence> complete;
    Ref<ID3D12Resource> staging;
    OK(p.d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&complete)));
    auto source=p.atlas[0]->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 size{};
    p.d->GetCopyableFootprints(&source,0,1,0,&layout,nullptr,nullptr,&size);
    CHECK(size>=bytes && layout.Footprint.RowPitch>=2*W*4);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=size; desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    OK(p.d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,dst,nullptr,IID_PPV_ARGS(&staging)));
    OK(p.alloc->Reset());
    OK(p.cmd->Reset(p.alloc.Get(),nullptr));
    D3D12_TEXTURE_COPY_LOCATION to{},from{};
    from.pResource=p.atlas[0].Get();
    to.pResource=staging.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint=layout;
    p.cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    OK(p.cmd->Close());
    ID3D12CommandList* cmds[]{p.cmd.Get()};
    p.queue->ExecuteCommandLists(1,cmds);
    OK(p.queue->Signal(complete.Get(),1));
    CHECK(waitTest([&]{return complete->GetCompletedValue()==1;}));
    result.resize(P);
    void* data{};
    D3D12_RANGE span{0,SIZE_T(size)};
    OK(staging->Map(0,&span,&data));
    for(unsigned y=0;y<H;++y)
        std::memcpy(&result[y*2*W],static_cast<const unsigned char*>(data)+layout.Offset+y*layout.Footprint.RowPitch,2*W*4);
    D3D12_RANGE empty{0,0};staging->Unmap(0,&empty);
    return 0;
}

#include "xr_display.inl"

int scene(host::StereoFeed& feed,XrTime time,unsigned frame,rcvr::fg::optics::Frame& f){
    RigInput raw{};
    raw.predictedNs=raw.controllerNs=time;
    Pose h{{31,22,157},detail::spin({0,0,1},.5)};
    raw.head={toXR(h),true};
    XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    for(unsigned i=0;i<2;++i){
        const auto p=compose(raw.head.pose,{{i?.033:-.033,0,0},{}});
        raw.eyes[i]={{p,true},{-.9,.79,.82,-.74},time};
        views[i].pose=host::xrPose(p);
        views[i].fov={-.9f,.79f,.82f,-.74f};
        f.jitterPx[i][0]=f.jitterPx[i][1]=0;
    }
    RigOrigin origin{yawAnchor({8,13,121},-5),true};
    auto rig=buildRig(raw,origin,W,H);
    CHECK(rig.valid&&host::FamilyOptics::prepare(feed.familyModel,raw,rig,views));
    feed.history.save(feed.familyLast,rig,views);
    f.pair=feed.history.entries[feed.familyLast&255];
    f.renderedSeq=feed.familyLast;f.stamp={17,frame};
    f.nearCm=5;f.farCm=5000;
    CHECK(rcvr::fg::optics::setRenderedHead(f,{0,0,0,0,0,0,true}));
    return 0;
}

// The recording contains real image planes, not live UE view constants.
// Emit synthetic constants only in this test and require their validation
// at the same host boundary used for engine-provided snapshots.
rcvr::fg::metadata::Evidence fixtureViews(const host::StereoFeed& feed,const amd::Config& cfg,
    Atlas a,const rcvr::fg::optics::Frame& f){
    rcvr::fg::metadata::Evidence ev{};
    REQUIRE(rcvr::fg::optics::apply(a,feed.familyModel,cfg,f,nullptr)==rcvr::fg::optics::Status::ok);
    ev.sceneFrame=uint32_t(3000+f.stamp.source);
    for(unsigned eye=0;eye<2;++eye){
        ev.stamps[eye]=f.stamp;
        ev.poseSequence[eye]=f.renderedSeq;
        auto& v=ev.eyes[eye];v.frame=ev.sceneFrame;
        v.region={eye*W,0,W,H};
        std::memcpy(v.projectionNoAA.v,a.cameras[eye].viewToClip,sizeof(v.projectionNoAA.v));
        std::memcpy(v.toPrevious.v,a.cameras[eye].clipToPrevious,sizeof(v.toPrevious.v));
        v.projection=v.projectionNoAA;v.toPreviousAA=v.toPrevious;
    }
    return ev;
}

int show(ID3D12Device* d,ID3D11Device5* receiver,LUID luid,DXGI_FORMAT fmt,const wchar_t* dll,bool mock,const uint8_t* capture=nullptr,const Options* overrideOpt=nullptr,bool (*verifyBound)()=nullptr){
    Options o{};
    o.provider=Provider::amd;o.device=d;o.receiver=receiver;o.adapter=luid;
    o.config={{W,H},{W,H},fmt,true,false,false};
    if(overrideOpt){
        CHECK(!mock&&capture&&verifyBound&&overrideOpt->provider==Provider::nvidia&&overrideOpt->nvidiaApi&&!overrideOpt->module);
        o.provider=overrideOpt->provider;o.nvidiaApi=overrideOpt->nvidiaApi;o.nvidiaConfig=overrideOpt->nvidiaConfig;
    }else if(mock){
        o.provider=Provider::nvidia;
        o.nvidiaApi=&fake;
        o.nvidiaConfig={d,"mock","cpu-only",L"",L""};
    }else{
        o.module=LoadLibraryExW(dll,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(o.module);
    }
    Runtime rt;
    const auto init=rt.init(o);
    if(o.module)CHECK(FreeLibrary(o.module));
    OK(init);
    if(overrideOpt&&!verifyBound()){
        CHECK(waitTest([&]{return rt.shutdown()!=E_PENDING;}));
        CHECK(false);
    }
    Producer producer;
    CHECK(!producer.init(d));
    Display display(receiver);
    auto& x=display.x;
    host::Theater screen;
    host::VendorOutput out;
    host::GpuTimer timer;
    auto feed=std::make_unique<host::StereoFeed>();
    feed->gpu.generation=17;
    screen.screen.make(x,2*W,H,false);
    out.prepare(x,screen,2*W,H);
    CHECK(display.original==screen.screen.chain&&display.middle==out.middle.screen.chain&&display.original!=display.middle);
    feed->projection.space=x.local;feed->projection.views=feed->views;feed->projection.viewCount=2;
    rcvr::readout::PrivatePlanes planes;
    OK(planes.init(d,W*2,H));
    host::FamilyPlaneProvider inbox;
    if(fmt==DXGI_FORMAT_R10G10B10A2_UNORM){
        LARGE_INTEGER stamp{};CHECK(QueryPerformanceCounter(&stamp));
        OK(planes.shareNamed(stamp.QuadPart,17,1));
        OK(inbox.openNamed(d,stamp.QuadPart,17,1,luid,2*W,H));
    }else{
        rcvr::readout::PlaneHandles handles{};
        OK(planes.share(handles));
        OK(inbox.open(d,17,handles));handles.close();
    }
    host::FamilyVendorInput source(rt,inbox,o.config);
    rcvr::direct::Link link{};
    feed->gpu.link=&link;
    struct Detach {host::StereoFeed& f;~Detach(){f.gpu.link=nullptr;}} detach{*feed};
    feed->family=true;feed->gpu.showing=true;feed->displayPeriod=interval;
    feed->familyModel=fmt==DXGI_FORMAT_R8G8B8A8_UNORM?host::FamilyOptics::Model::rogueCity:
        host::FamilyOptics::Model::unfinishedBusiness;
    const unsigned frames=capture?2:9;
    for(unsigned frame=1;frame<=frames;++frame){
        CHECK(waitTest([&]{return rt.ready();}));
        CHECK(source.collect()&&planes.reusable());
        CHECK(!producer.prepare(frame,fmt,&planes,capture?capture+4*bytes*(frame-1):nullptr));
        Pixels before,after;
        CHECK(!snapshot(producer,before));
        const XrTime sample=zero+2*frame*interval;
        feed->familyLast=1000+2*frame;
        for(unsigned i=0;i<2;++i){
            auto& v=feed->views[i];
            v.subImage={display.original,{{int(i*W),3},{int(W),int(H)-6}},0};
            v.fov={-.9f+.08f*i,.82f+.08f*i,.76f,-.74f};
            v.pose.position={(i?.032f:-.032f)+frame*.002f,1.7f,-float(frame)*.006f};
            v.pose.orientation={0,std::sin(frame*.004f),0,std::cos(frame*.004f)};
        }
        rcvr::fg::optics::Frame camera{};
        CHECK(!scene(*feed,sample,frame,camera));
        auto metadata=producer.inputs;
        metadata.depth={};metadata.velocity={};
        for(auto& region:metadata.regions)region.packedUE(capture?Curve::ueSignedSquare:Curve::ueLinear);
        auto measured=fixtureViews(*feed,o.config,metadata,camera);
        auto stale=measured;stale.poseSequence[1]--;
        CHECK(inbox.offer(metadata,camera,producer.fence.Get(),frame,stale)==E_INVALIDARG);
        auto mixed=measured;mixed.eyes[0].frame++;
        CHECK(inbox.offer(metadata,camera,producer.fence.Get(),frame,mixed)==E_INVALIDARG);
        CHECK(inbox.offer(metadata,camera,producer.fence.Get(),frame+1,measured)==E_PENDING);
        metadata.verifiedMotion=false;
        CHECK(inbox.offer(metadata,camera,producer.fence.Get(),frame,measured)==E_INVALIDARG);
        metadata.verifiedMotion=true;
        OK(inbox.offer(metadata,camera,producer.fence.Get(),frame,measured));
        CHECK(!planes.reusable());
        source.pollSource(*feed,sample+interval);
        CHECK(source.accepted==frame&&!source.rejected);
        feed->history.submitted=sample;
        HRESULT ready=E_PENDING;
        CHECK(waitTest([&]{ready=source.route.pollReady();return ready!=E_PENDING;}));
        const bool generated=frame!=1&&frame!=8&&!(mock&&(frame==4||frame==5));
        CHECK(ready==(generated?S_OK:S_FALSE));
        Pixels normal=before;
        if(fmt==DXGI_FORMAT_R10G10B10A2_UNORM)
            for(auto& c:normal)c=0xff000000u|((c>>2)&255u)|(((c>>12)&255u)<<8)|(((c>>22)&255u)<<16);
        display.frame=frame;
        for(unsigned endpoint=0;endpoint<2;++endpoint){
            display.next=sample+(2+endpoint)*interval;
            display.expectMiddle=generated&&!endpoint;
            host::Period period(x);
            if(!endpoint)screen.screen.draw([&](host::Surface&,ID3D11Texture2D* dstImage){
                x.gfx.context->UpdateSubresource(dstImage,0,nullptr,normal.data(),2*W*4,0);
            });
            auto* normalTexture=images(display.original).last();
            CHECK(host::tests::read(x.gfx,normalTexture)==normal);
            const auto* layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&feed->projection);
            auto made=out.present(x,screen,timer,source,*feed,period.state.predictedDisplayTime,
                period.state.predictedDisplayPeriod,!endpoint,layer);
            CHECK(made==display.expectMiddle&&source.route.available());
            CHECK(period.end(layer)==XR_SUCCESS);
            CHECK(host::tests::read(x.gfx,normalTexture)==normal);
            CHECK(images(display.original).released==frame);
            CHECK(images(display.middle).released==display.generated);
            if(made){
                auto* mid=images(display.middle).last();
                CHECK(mid!=normalTexture);
                auto pixels=host::tests::read(x.gfx,mid);
                if(!mock)CHECK(pixels!=normal);
                for(unsigned eye=0;eye<2;++eye){
                    if(capture){
                        unsigned changed=0, lit=0, leftCost=0, swapCost=0;
                        for(unsigned y=0;y<H;++y)for(unsigned col=0;col<W;++col){
                            const auto i=y*2*W+eye*W+col;
                            const auto other=y*2*W+(1-eye)*W+col;
                            if((pixels[i]&0xffffff)!=(normal[i]&0xffffff))++changed;
                            if((pixels[i]&0xffffff)!=0)++lit;
                            for(unsigned n:{0u,8u,16u}){
                                int c=(pixels[i]>>n)&255u;
                                leftCost+=std::abs(c-int((normal[i]>>n)&255u));
                                swapCost+=std::abs(c-int((normal[other]>>n)&255u));
                            }
                        }
                        std::printf("eye %u mid: changed=%u lit=%u native_mae=%.3f swapped_mae=%.3f\n",
                            eye,changed,lit,double(leftCost)/(W*H*3),double(swapCost)/(W*H*3));
                        CHECK(changed>W*H/100&&lit>W*H/3&&leftCost<swapCost);
                        continue;
                    }
                    unsigned sum=0,count=0,bleed=0;
                    for(unsigned y=80;y<176;++y)for(unsigned col=0;col<W;++col){
                        const auto pixel=pixels[y*2*W+eye*W+col];
                        if(((pixel>>(8*eye))&255u)>120){sum+=col;++count;}
                        if(((pixel>>(8*(1-eye)))&255u)>120)++bleed;
                    }
                    const float center=count?float(sum)/count:-1.f;
                    const float expected=(eye?W-128-frame*12:64+frame*12)+31.5f+(mock?0.f:(eye?6.f:-6.f));
                    CHECK(count>5000&&count<7300&&!bleed&&std::abs(center-expected)<3.f);
                }
            }
        }
        CHECK(!snapshot(producer,after)&&after==before);
        producer.release();
    }
    CHECK(out.generated==(capture?1u:mock?5u:7u)&&display.generated==out.generated&&display.ends==2*frames&&!display.phase);
    // At native refresh the second real endpoint must bypass the SDK. It
    // still has to return the producer's fences so the slot can be reused.
    CHECK(waitTest([&]{return rt.ready();}));
    CHECK(source.collect()&&planes.reusable());
    CHECK(!producer.prepare(frames+1,fmt,&planes));
    rcvr::fg::optics::Frame next{};
    ++feed->familyLast;
    CHECK(!scene(*feed,feed->history.submitted+interval,frames+1,next));
    OK(inbox.offer(producer.inputs,next,producer.fence.Get(),frames+1,fixtureViews(*feed,o.config,producer.inputs,next)));
    source.pollSource(*feed,feed->history.submitted+interval*2);
    CHECK(source.fast==1&&source.accepted==frames&&rt.ready()&&planes.reusable());
    source.route.attach(nullptr);
    CHECK(waitTest([&]{return rt.shutdown()!=E_PENDING;}));OK(rt.shutdown());
    CHECK(source.collect(true)&&inbox.retiredSource()==frames+1&&!inbox.failed());
    OK(inbox.close());OK(planes.retire());
    std::printf("PASS %s %u-bit, simulated XR: shared D3D12 depth+motion, %u xrEndFrame, %u routed pairs, %u real atlas and swapchain images unchanged, cut + warmup\n",
        overrideOpt?"NVIDIA DLSS-G":mock?"mock NVIDIA":"AMD FI",fmt==DXGI_FORMAT_R8G8B8A8_UNORM?8u:10u,display.ends,display.generated,frames);
    return 0;
}
}

#ifndef RCVR_EMBED_XR_REPLAY
int wmain(int argc,wchar_t** argv){
    setbuf(stdout,nullptr);CHECK(argc==2||argc==3);
    Ref<IDXGIFactory4> factory;OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId==0x1414&&(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d;OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    Ref<ID3D11Device> d11;OK(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr));
    Ref<ID3D11Device5> receiver;OK(d11.As(&receiver));
    std::puts("Microsoft WARP, AMD FI + NVIDIA mock, simulated XR, no hardware adapter");
    try{
        if(argc==3){
            std::puts("AMD FI offline replay, two captured game frames, simulated cameras and XR");
            std::vector<uint8_t> in(bytes*8);
            auto* file=_wfopen(argv[2],L"rb");
            CHECK(file&&std::fread(in.data(),1,in.size(),file)==in.size()&&std::fgetc(file)==EOF);
            CHECK(!std::fclose(file));
            return show(d.Get(),receiver.Get(),desc.AdapterLuid,DXGI_FORMAT_R8G8B8A8_UNORM,argv[1],false,in.data());
        }
        for(auto fmt:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM})
            for(bool mock:{false,true})CHECK(!show(d.Get(),receiver.Get(),desc.AdapterLuid,fmt,argv[1],mock));
    }catch(const std::exception& e){std::fprintf(stderr,"XR exception: %s\n",e.what());return 1;}
    return 0;
}
#endif
