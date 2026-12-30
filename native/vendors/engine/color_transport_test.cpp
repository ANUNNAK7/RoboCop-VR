// Reuse the production-provider WARP fixture and its synthetic UE receipts.
// No vendor SDK, hardware GPU or installed game is accessed by this test.
#define wmain rcvr_family_probe_standalone
#include "family_probe_test.cpp"
#undef wmain

namespace {
namespace ro=rcvr::readout;
constexpr auto rt=D3D12_RESOURCE_STATE_RENDER_TARGET;
constexpr UINT W=4224,H=2376;

struct Capture {
    Harness h;
    ro::PrivateColor writer;
    Ref<ID3D12Resource> rendered,readback;
    Ref<ID3D12DescriptorHeap> heap;
    Ref<ID3D12Fence> unblock,checked;
    Ref<ID3D12GraphicsCommandList> list;
    Ref<ID3D12CommandAllocator> alloc;
    const DXGI_FORMAT fmt;
    // Keep named Z/MV writer handles alive as the game would.
    std::unique_ptr<ro::planes::Names> names;
    explicit Capture(bool ub):h(ub),fmt(ub?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM){
        auto* d=h.d.Get();
        h.config.colorFormat=fmt;
        REQUIRE(writer.init(d,0,W,H,fmt)==E_INVALIDARG);
        REQUIRE(writer.init(d,7,W-1,H,fmt)==E_INVALIDARG);
        REQUIRE(writer.init(d,7,W,H,DXGI_FORMAT_R16G16B16A16_FLOAT)==E_INVALIDARG);
        OK(writer.init(d,7,W,H,fmt));
        if(ub){
            OK(h.inbox.close());
            LONG64 token=(LONG64(GetCurrentProcessId())<<16)+13;
            constexpr int slot=2;
            auto id=d->GetAdapterLuid();
            names.reset(new ro::planes::Names(token,7,slot));
            OK(names->reserve(false));
            ID3D12DeviceChild* objects[]{h.depth.Get(),h.motion.Get(),h.produced.Get(),h.returned.Get()};
            OK(names->transfer(d,objects));REQUIRE(SetEvent(names->writer));
            OK(h.inbox.openNamed(d,token,7,slot,id,h.scene.atlasWidth,h.scene.atlasHeight,h.consumer.Get()));
            REQUIRE(writer.shareNamed(token,6,slot)==E_INVALIDARG);
            OK(writer.shareNamed(token,7,slot));
            REQUIRE(h.inbox.openColorNamed(token+1,7,slot,id,W,H,fmt)==E_INVALIDARG);
            REQUIRE(h.inbox.openColorNamed(token,7,slot+1,id,W,H,fmt)==E_INVALIDARG);
            REQUIRE(h.inbox.openColorNamed(token,6,slot,id,W,H,fmt)==E_INVALIDARG);
            REQUIRE(h.inbox.openColorNamed(token,7,slot,id,W-2,H,fmt)==E_INVALIDARG);
            OK(h.inbox.openColorNamed(token,7,slot,id,W,H,fmt));
            ro::ColorReader other;
            REQUIRE(FAILED(other.openNamed(d,token,7,slot,id,W,H,fmt)));
            ro::PrivateColor otherWriter;
            OK(otherWriter.init(d,7,2,2,fmt));
            REQUIRE(FAILED(otherWriter.shareNamed(token,7,slot)));
            OK(otherWriter.retire());
        }else{
            ro::ColorHandles handles{};
            OK(writer.share(handles));
            auto bad=handles;bad.generation++;
            REQUIRE(h.inbox.openColor(bad)==E_INVALIDARG);
            bad=handles;bad.adapter.LowPart++;
            REQUIRE(h.inbox.openColor(bad)==E_INVALIDARG);
            bad=handles;bad.format=DXGI_FORMAT_R10G10B10A2_UNORM;
            REQUIRE(h.inbox.openColor(bad)==E_INVALIDARG);
            bad=handles;bad.returned=handles.produced;
            REQUIRE(h.inbox.openColor(bad)==E_INVALIDARG);
            OK(h.inbox.openColor(handles));
            REQUIRE(h.inbox.openColor(handles)==E_INVALIDARG);
            handles.close();
        }
        OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
        OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&list)));
        OK(list->Close());
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&unblock)));
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&checked)));
        D3D12_HEAP_PROPERTIES mem{};mem.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=W;desc.Height=H;
        desc.Format=ub?DXGI_FORMAT_R10G10B10A2_TYPELESS:fmt;
        desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        OK(d->CreateCommittedResource(&mem,D3D12_HEAP_FLAG_NONE,&desc,rt,nullptr,IID_PPV_ARGS(&rendered)));
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=1;hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));
        D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=fmt;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
        d->CreateRenderTargetView(rendered.Get(),&view,heap->GetCPUDescriptorHandleForHeapStart());
        mem.Type=D3D12_HEAP_TYPE_READBACK;
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=2048;desc.Height=1;
        desc.Format=DXGI_FORMAT_UNKNOWN;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        OK(d->CreateCommittedResource(&mem,D3D12_HEAP_FLAG_NONE,&desc,ro::planes::dst,nullptr,IID_PPV_ARGS(&readback)));
    }
    void begin(){
        OK(alloc->Reset());OK(list->Reset(alloc.Get(),nullptr));
    }
    void run(){
        OK(list->Close());ID3D12CommandList* lists[]{list.Get()};
        h.producer->ExecuteCommandLists(1,lists);
    }
    void submit(uint64_t source,bool block=false){
        begin();
        auto* cmd=list.Get();
        auto* image=rendered.Get();
        REQUIRE(writer.record(cmd,source,image,D3D12_RESOURCE_STATE_COMMON)==E_INVALIDARG);
        REQUIRE(writer.record(cmd,source,image,rt,h.d.Get())==E_INVALIDARG);
        REQUIRE(writer.record(cmd,source,h.color.Get(),rt)==E_INVALIDARG);
        REQUIRE(writer.record(cmd,source,image,rt,nullptr,nullptr,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)==E_INVALIDARG);
        if(h.ub)REQUIRE(writer.record(cmd,source,image,rt)==E_INVALIDARG);
        const auto rtv=heap->GetCPUDescriptorHandleForHeapStart();
        static constexpr float left[]={1,0,0,1},right[]={0,1,0,1},overlay[]={0,0,1,1};
        D3D12_RECT rects[]={{0,0,W/2,H},{W/2,0,W,H}};
        cmd->ClearRenderTargetView(rtv,left,1,&rects[0]);
        cmd->ClearRenderTargetView(rtv,right,1,&rects[1]);
        const D3D12_RESOURCE_STATES states[]={rt,ro::planes::src,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|ro::planes::read,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,ro::planes::read};
        const auto before=states[(source-1)%5];
        D3D12_RESOURCE_BARRIER b{};b.Transition={image,0,rt,before};
        if(before!=rt)cmd->ResourceBarrier(1,&b);
        OK(writer.record(cmd,source,image,before,nullptr,nullptr,fmt));
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        if(before!=rt)cmd->ResourceBarrier(1,&b);
        // Simulated HUD after the copy must never appear in the private image.
        cmd->ClearRenderTargetView(rtv,overlay,0,nullptr);
        REQUIRE(writer.record(cmd,source+1,image,rt,nullptr,nullptr,fmt)==E_PENDING);
        REQUIRE(!writer.reusable()&&writer.poll()==E_PENDING&&writer.retire()==E_PENDING);
        if(block)OK(h.producer->Wait(unblock.Get(),source));
        run();
        OK(writer.submitted(h.producer.Get(),cmd));
        REQUIRE(writer.submitted(h.producer.Get(),cmd)==E_INVALIDARG);
        REQUIRE(writer.discardUnsubmitted(cmd)==E_INVALIDARG);
        if(!block)ready();
    }
    void ready(){
        eventually([&]{return writer.poll()==S_OK;});
        REQUIRE(!writer.reusable()&&writer.retire()==E_PENDING);
    }
    VendorScene next(Pattern pattern=Pattern::good){
        auto s=h.next(pattern);
        REQUIRE(h.offer(s)==E_INVALIDARG); // external color fence injection
        REQUIRE(h.inbox.offerScene(s,h.config)==E_INVALIDARG); // image injection
        s.color.image={};
        return s;
    }
    HRESULT offer(const VendorScene& s){return h.inbox.offerScene(s,h.config);}
    void assertBusy(){
        REQUIRE(!writer.reusable()&&writer.retire()==E_PENDING);
        REQUIRE(h.returned->GetCompletedValue()+1==h.ordinal);
    }
    void assertFree(){
        REQUIRE(h.returned->GetCompletedValue()==h.ordinal);
        REQUIRE(h.inbox.retiredSource()==h.ordinal&&writer.reusable());
        REQUIRE(h.d->GetDeviceRemovedReason()==S_OK);
    }
    void readPixels(ID3D12Resource* image){
        begin();
        D3D12_RESOURCE_BARRIER b{};b.Transition={rendered.Get(),0,rt,ro::planes::src};
        list->ResourceBarrier(1,&b);
        for(unsigned i=0;i<4;i++){
            D3D12_TEXTURE_COPY_LOCATION src{},dst{};
            src.pResource=i<2?image:rendered.Get();
            dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dst.PlacedFootprint={i*512ull,{i<2?fmt:rendered->GetDesc().Format,1,1,1,256}};
            UINT x=(i%2?3:1)*W/4,y=H/2;
            D3D12_BOX box{x,y,0,x+1,y+1,1};
            list->CopyTextureRegion(&dst,0,0,0,&src,&box);
        }
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        list->ResourceBarrier(1,&b);
        run();
        OK(h.producer->Signal(checked.Get(),h.ordinal));
        eventually([&]{return checked->GetCompletedValue()==h.ordinal;});
        void* ptr{};
        OK(readback->Map(0,nullptr,&ptr));
        auto pixel=[&](unsigned i){return static_cast<const uint32_t*>(ptr)[i*128];};
        const unsigned bits=h.ub?10:8;
        const uint32_t ones=(1u<<bits)-1,alpha=UINT32_MAX<<(3*bits);
        REQUIRE(pixel(0)==(alpha|ones)&&pixel(1)==(alpha|(ones<<bits)));
        REQUIRE(pixel(2)==(alpha|(ones<<(bits*2)))&&pixel(2)==pixel(3));
        D3D12_RANGE empty{0,0};readback->Unmap(0,&empty);
    }
    void consume(const VendorScene& s){
        VendorPacket pkt{};
        eventually([&]{return h.inbox.acquire(pkt);});
        REQUIRE(pkt.camera.stamp.matches(s.pose.stamp)&&pkt.completedValue==h.ordinal);
        REQUIRE(pkt.atlas.color.resource&&pkt.atlas.color.resource!=rendered.Get());
        REQUIRE(pkt.atlas.color.state==ro::planes::src&&pkt.atlas.color.desc.Format==fmt);
        REQUIRE(h.inbox.skip(h.ordinal)==E_PENDING&&h.inbox.close()==E_PENDING);
        assertBusy();readPixels(pkt.atlas.color.resource);assertBusy();
        h.inbox.release(pkt.camera.stamp);
        assertFree();
        REQUIRE(offer(s)==E_INVALIDARG&&h.inbox.skip(h.ordinal)==E_INVALIDARG);
    }
    void exercise(){
        // Color ready before Z/MV. A failed skip must retain the color.
        submit(1);
        REQUIRE(h.inbox.skip(1)==E_PENDING&&!writer.reusable());
        auto s=next();
        auto bad=s;bad.pose.stamp.generation++;
        REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.color.stamp.source++;
        REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.rgb.source++;
        REQUIRE(offer(bad)==E_INVALIDARG);
        bad=s;bad.color.hudless=false;
        REQUIRE(offer(bad)==E_INVALIDARG);
        h.stall();OK(offer(s));assertBusy();
        REQUIRE(h.inbox.pollCoverage()==E_PENDING);
        h.resume();consume(s);

        // Z/MV ready before color, including an explicit queue-side stall.
        s=next();REQUIRE(offer(s)==E_PENDING);
        submit(h.ordinal,true);
        REQUIRE(writer.poll()==E_PENDING&&offer(s)==E_PENDING&&!h.inbox.coveragePending());
        REQUIRE(h.inbox.skip(h.ordinal)==E_PENDING);assertBusy();
        OK(unblock->Signal(h.ordinal));ready();
        OK(offer(s));consume(s);

        // A failed probe and a skipped probe each acknowledge BOTH fences.
        s=next(Pattern::empty);submit(h.ordinal);OK(offer(s));h.finish(false);
        REQUIRE(h.inbox.lastCoverage().reason==cv::Reason::emptyDepth);assertFree();
        s=next();submit(h.ordinal);h.stall();OK(offer(s));
        REQUIRE(h.inbox.skip(h.ordinal)==E_PENDING);assertBusy();
        h.resume();h.finish(false);assertFree();
        s=next();submit(h.ordinal);OK(h.inbox.skip(h.ordinal));assertFree();
        s=next();submit(h.ordinal);h.stall();OK(offer(s));
        REQUIRE(h.inbox.close()==E_PENDING);assertBusy();h.resume();
        eventually([&]{return h.inbox.close()==S_OK;});assertFree();

        // Never submit the discarded list or reissue its source ordinal.
        begin();
        OK(writer.record(list.Get(),h.ordinal+1,rendered.Get(),rt,nullptr,nullptr,fmt));
        OK(list->Close());
        OK(writer.discardUnsubmitted(list.Get()));
        begin();
        REQUIRE(writer.record(list.Get(),h.ordinal+1,rendered.Get(),rt,nullptr,nullptr,fmt)==E_INVALIDARG);
        OK(list->Close());
        OK(writer.retire());
        std::printf("PASS %s, 6 synthetic receipts, stereo pixels red/green, post-copy HUD blue excluded\n",
            h.ub?"UB RGB10A2 named":"RC RGBA8 anonymous");
    }
};
#include "color_world.inl"
}
#ifndef RCVR_COLOR_FULL
int wmain(int argc,wchar_t** argv){
    REQUIRE(argc>=1&&argc<=3);
    Capture(false).exercise();
    Capture(true).exercise();
    if(argc>=2)replayWorld(argv[1]);
    if(argc==3)replayWorld(argv[2],true);
    std::puts("WARP only: early/late color, stalled probe, held lease, skip, close, cancel and sample validation passed");
    return 0;
}
#endif
