// Real full-resolution post-tonemap R10 color, depth, packed velocity,
// pose markers and two-eye engine matrices. The QA list IDs and AA
// companion matrix are reconstructed. Pose history comes from the same
// simulated XR session that drove the game. WARP and the explicit RTX
// replay have separate binaries and mutually exclusive entry points.
#define RCVR_COLOR_FULL
#include "color_transport_test.cpp"
#include "../../host/selftest.hpp"
#include "../../host/vendor_wire.hpp"
#ifdef RCVR_COLOR_FULL_RTX
#include "../nvidia/verified.hpp"
#endif

namespace {
#ifdef RCVR_COLOR_FULL_RTX
struct Hardware {
    Ref<IDXGIAdapter1> adapter;
    rcvr::nvidia::VerifiedDlssg verified;
    const wchar_t* data{};
    void start(const wchar_t* bridge,const wchar_t* feature,const wchar_t* dir){
        OK(verified.load(bridge,feature));
        data=dir;
        Ref<IDXGIFactory4> factory;OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        for(unsigned n=0;;++n){
            Ref<IDXGIAdapter1> next;
            auto hr=factory->EnumAdapters1(n,&next);
            if(hr==DXGI_ERROR_NOT_FOUND)break;
            OK(hr);
            DXGI_ADAPTER_DESC1 desc{};OK(next->GetDesc1(&desc));
            if(desc.VendorId==0x10de&&!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&
               !std::wcscmp(desc.Description,L"NVIDIA GeForce RTX 5080")){
                REQUIRE(!adapter);adapter=next;
            }
        }
        REQUIRE(adapter);
        Ref<IDXGIAdapter3> info;OK(adapter.As(&info));
        DXGI_QUERY_VIDEO_MEMORY_INFO mem{};OK(info->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&mem));
        REQUIRE(mem.Budget>mem.CurrentUsage&&mem.Budget-mem.CurrentUsage>=4ull*1024*1024*1024);
    }
};
Hardware* hardware{};
#endif
#include "color_full_fi.inl"
#include "color_full_xr.inl"
struct RawSurface {
    Ref<ID3D12Resource> image,upload,check;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT from{},to{};
    D3D12_RESOURCE_STATES state{};
    DXGI_FORMAT view{};
    unsigned row{},height{},filePitch{};
    std::wstring path;

    void init(ID3D12Device* d,unsigned width,unsigned h,DXGI_FORMAT typed){
        view=typed;
        const bool z=typed==DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        state=z?D3D12_RESOURCE_STATE_DEPTH_WRITE:rt;
        height=h;row=width*(typed==DXGI_FORMAT_R16G16B16A16_UNORM?8:4);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=h;
        desc.Format=z?DXGI_FORMAT_R32G8X24_TYPELESS:typed;
        desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        desc.Flags=z?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&image)));
        auto footprint=[&](auto& location){
            UINT rows{};UINT64 bytes{};
            d->GetCopyableFootprints(&desc,0,1,0,&location,&rows,&bytes,nullptr);
            REQUIRE(!location.Offset&&rows==height&&bytes==row&&location.Footprint.RowPitch>=row);
        };
        footprint(from);
        desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        if(z)desc.Format=DXGI_FORMAT_R32_FLOAT;
        footprint(to);
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Height=1;desc.Format=DXGI_FORMAT_UNKNOWN;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;desc.Width=uint64_t(from.Footprint.RowPitch)*height;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                                      nullptr,IID_PPV_ARGS(&upload)));
        heap.Type=D3D12_HEAP_TYPE_READBACK;desc.Width=uint64_t(to.Footprint.RowPitch)*height;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,ro::planes::dst,nullptr,IID_PPV_ARGS(&check)));
    }
    void stage(ID3D12GraphicsCommandList* cmd,const std::wstring& file){
        path=file;
        auto* raw=_wfopen(file.c_str(),L"rb");REQUIRE(raw);
        REQUIRE(!std::fseek(raw,0,SEEK_END));
        const auto size=std::ftell(raw);REQUIRE(size>0&&!std::fseek(raw,0,SEEK_SET));
        filePitch=unsigned(size)/height;
        REQUIRE(filePitch*height==unsigned(size)&&filePitch>=row&&filePitch<=row+511&&filePitch%256==0);
        D3D12_RANGE empty{0,0};void* ptr{};
        OK(upload->Map(0,&empty,&ptr));
        auto* mapped=static_cast<uint8_t*>(ptr);
        for(unsigned y=0;y<height;++y){
            REQUIRE(std::fread(mapped+y*from.Footprint.RowPitch,1,row,raw)==row);
            if(row!=filePitch)REQUIRE(!std::fseek(raw,filePitch-row,SEEK_CUR));
        }
        upload->Unmap(0,nullptr);REQUIRE(!std::fclose(raw));
        D3D12_RESOURCE_BARRIER b{};b.Transition={image.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,ro::planes::dst};
        cmd->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION src{},dst{};
        src.pResource=upload.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;src.PlacedFootprint=from;
        dst.pResource=image.Get();
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        cmd->ResourceBarrier(1,&b);
    }
    void snapshot(ID3D12GraphicsCommandList* cmd,const rcvr::amd::Texture& imported){
        REQUIRE(imported.resource&&imported.resource!=image.Get()&&
                imported.desc.Format==to.Footprint.Format&&imported.desc.Width==to.Footprint.Width&&
                imported.desc.Height==height&&imported.state==(view==DXGI_FORMAT_R10G10B10A2_UNORM?ro::planes::src:ro::planes::read));
        D3D12_RESOURCE_BARRIER b{};b.Transition={imported.resource,0,imported.state,ro::planes::src};
        if(imported.state!=ro::planes::src)cmd->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION src{},dst{};
        src.pResource=imported.resource;
        dst.pResource=check.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=to;
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        if(imported.state!=ro::planes::src)cmd->ResourceBarrier(1,&b);
    }
    void compare(){
        void* ptr{};OK(check->Map(0,nullptr,&ptr));
        auto* raw=_wfopen(path.c_str(),L"rb");REQUIRE(raw);
        std::vector<uint8_t> line(filePitch);
        for(unsigned y=0;y<height;++y){
            REQUIRE(std::fread(line.data(),1,filePitch,raw)==filePitch);
            REQUIRE(!std::memcmp(line.data(),static_cast<uint8_t*>(ptr)+y*to.Footprint.RowPitch,row));
        }
        REQUIRE(std::fgetc(raw)==EOF&&!std::fclose(raw));
        D3D12_RANGE none{0,0};check->Unmap(0,&none);
    }
};
struct Token {
    unsigned sample{},at{},device{},chain{},generation{},source{},pose{},depth{},mv{},rgb{},ue{};
    unsigned display{},anchor{},l{},r{},edge{},epoch{},ticket{};
    explicit Token(const wchar_t* fields){
        REQUIRE(std::swscanf(fields,L"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
            &sample,&at,&device,&chain,&generation,&source,&pose,&depth,&mv,&rgb,&ue,&display,&anchor,&l,&r,&edge,&epoch,&ticket)==18);
        REQUIRE(device&&chain&&generation&&source&&pose&&depth&&mv&&rgb&&ue);
    }
};
void captured(bool ub,const std::wstring& root,const wchar_t* log,const Token (&tokens)[2],const wchar_t* trace,
              const wchar_t* sdk,bool present,LONG64 session,bool late=false){
    const bool writer=session&&!present,reader=session&&present;
    const auto& start=tokens[0];auto& end=tokens[1];
    REQUIRE(end.sample==start.sample+1&&end.source==start.source+1&&end.at==start.at+1&&
        end.generation==start.generation&&end.device==start.device&&end.chain==start.chain&&
        end.ue==start.ue+1&&end.pose>start.pose&&end.pose-start.pose<4);
#ifdef RCVR_COLOR_FULL_RTX
    REQUIRE(hardware&&hardware->adapter&&sdk&&!writer&&!reader);
    Harness h(ub,hardware->adapter.Get());
#else
    Harness h(ub);
#endif
    OK(h.inbox.close());
    h.depth.Reset();h.motion.Reset();h.color.Reset();
    h.config.colorFormat=DXGI_FORMAT_R10G10B10A2_UNORM;
    const auto model=ub?host::FamilyOptics::Model::unfinishedBusiness:host::FamilyOptics::Model::rogueCity;
    auto* d=h.d.Get();const auto aw=h.scene.atlasWidth,ah=h.scene.atlasHeight;
    auto gen=start.generation;const LONG64 token=session?session:(LONG64(GetCurrentProcessId())<<16)+(ub?13:14);
    RawSurface pre,z,mv;
    if(!reader){
        pre.init(d,W,H,h.config.colorFormat);z.init(d,aw,ah,DXGI_FORMAT_D32_FLOAT_S8X24_UINT);
        mv.init(d,aw,ah,DXGI_FORMAT_R16G16B16A16_UNORM);
    }
    auto* list=h.list.Get();
    auto begin=[&]{OK(h.alloc->Reset());OK(list->Reset(h.alloc.Get(),nullptr));};
    auto submit=[&]{
        OK(list->Close());ID3D12CommandList* batch[]{list};h.producer->ExecuteCommandLists(1,batch);
    };
    auto feed=std::make_unique<host::StereoFeed>();
    feed->gpu.generation=gen;feed->gpu.token=token;feed->family=feed->gpu.showing=true;feed->familyModel=model;
    rcvr::direct::FamilyTags tags{};tags.generation=gen;feed->gpu.tags=&tags;
    rcvr::direct::Link link{};link.token=token;link.generation=gen;
    feed->gpu.link=&link;feed->gpu.width=W;feed->gpu.pairHeight=H;feed->gpu.greenShift=12;
    struct Reset {host::StereoFeed& f;~Reset(){f.gpu.tags=nullptr;f.gpu.link=nullptr;f.gpu.waiting=0;}} reset{*feed};
    recordedHistory(feed->history,trace,start.pose,end.pose);
    const auto dt=feed->history.entries[end.pose&255].predicted-feed->history.entries[start.pose&255].predicted;
    FullFI engine;
    if(sdk)engine.init(h,sdk);
    host::FamilyWireRing ring;
    std::unique_ptr<replayXR::Show> display;
    if(present){
        host::FamilyVendorInput::Provider& input=reader?static_cast<host::FamilyVendorInput::Provider&>(ring):h.inbox;
        display=std::make_unique<replayXR::Show>(engine,h,*feed,input);
    }
    md::Confirmed prior{};md::world::Origin origin{};
    for(auto& t:tokens){
        const auto first=t.source==start.source;
        const int slot=int((t.source-1)%rcvr::direct::ringSize);
        ro::PrivatePlanes planes;ro::PrivateColor color;
        host::VendorWire wire;
        const auto prefix=root+(ub?L"\\ub-":L"\\rc-"),suffix=std::to_wstring(t.sample)+L".raw";
        const auto& e=feed->history.entries[t.pose&255];
        auto post=prefix+L"post"+suffix;
        auto* raw=_wfopen(post.c_str(),L"rb");REQUIRE(raw);
        std::vector<uint32_t> row(W);
        REQUIRE(!std::fseek(raw,host::marker::row(H)*W*4,SEEK_SET));
        REQUIRE(std::fread(row.data(),4,W,raw)==W&&!std::fclose(raw));
        const auto id=host::marker::readPose(row.data(),W,H,12);
        const int low=host::marker::readFamily(row.data(),W,H,12);
        REQUIRE(id==t.pose&&unsigned(low)==(id&255));
        rcvr::direct::store(tags.pose[slot],rcvr::direct::poseTag(t.source,id));
        rcvr::direct::store(tags.word[slot],rcvr::direct::familyTag(t.source,low));
        host::DirectVendorFrame joined{};
        if(reader){
            engine.wait([&]{auto hr=wire.open(token,gen,slot,false);REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
            engine.wait([&]{auto hr=wire.read(t.source,id,joined);REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
            host::DirectVendorFrame wrong{};
            REQUIRE(wire.read(t.source,id+256,wrong)==E_INVALIDARG&&!wrong.session);
            REQUIRE(wire.read(t.source+1,id,wrong)==E_INVALIDARG&&!wrong.session);
            REQUIRE(wire.read(t.source+rcvr::direct::ringSize,id,wrong)==E_PENDING&&!wrong.session);
            REQUIRE(joined.cameras.eyes[0].frame==t.ue&&joined.cameras.eyes[1].frame==t.ue&&joined.finalSerial==t.display);
            pre.path=prefix+L"pre"+suffix;
        }else{
            OK(planes.init(d,aw,ah));OK(color.init(d,gen,W,H,h.config.colorFormat));
            OK(planes.shareNamed(token,gen,slot));OK(color.shareNamed(token,gen,slot));
            begin();
            pre.stage(list,prefix+L"pre"+suffix);z.stage(list,prefix+L"zlast"+suffix);mv.stage(list,prefix+L"mv"+suffix);
            OK(planes.record(list,t.source,z.image.Get(),z.state,z.view));
            OK(planes.record(list,t.source,mv.image.Get(),mv.state,mv.view));
            OK(color.record(list,t.source,pre.image.Get(),pre.state));
            submit();OK(planes.submitted(h.producer.Get(),list));OK(color.submitted(h.producer.Get(),list));
            LoggedPose measured(log,t.at,h.scene);
            REQUIRE(measured.views[0].frame==t.ue&&measured.views[1].frame==t.ue);
            VendorScene s{};s.frame={t.device,t.chain,gen,t.source,t.at};
            auto& p=s.passes;p.queue=19;p.reset=first;p.scene=h.scene;
            p.scene.depth=t.depth;p.scene.motion=t.mv;p.scene.color=t.rgb;
            p.z={s.frame,1,t.depth,3,16,96};p.mv={s.frame,2,t.mv,4,4,ub?8u:64u};
            p.rgb={s.frame,3,t.rgb,5,4,ub?64u:192u};
            const uint64_t queues[]={p.queue,p.queue};
            md::CameraPair pair{};
            REQUIRE(md::capturePair(p,s.frame,measured.views,queues,3,false,pair));
            namespace fc=host::fcDirect;
            fc::Report report{s.frame,fc::Status::candidate,t.display,p.queue,t.epoch,24,W,H,t.anchor,t.l,t.r,t.edge,1,
                              fc::Edge::draw,t.ticket,true};
            host::DirectVendorFrame::Copies evidence{p.z,p.mv,{s.frame,t.epoch,t.display,24,W,H,t.ticket},
                                                    p.queue,t.display,true,false,true,true};
            eventually([&]{return planes.poll()==S_OK&&color.poll()==S_OK;});
            REQUIRE(host::DirectVendorFrame::seal(token,p,pair,measured.world,evidence,report,
                                                  float(dt*1.e-6),first,joined));
            if(writer){
                OK(wire.open(token,gen,slot,true));
                host::VendorWire duplicate;
                REQUIRE(duplicate.open(token,gen,slot,true)==HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
                REQUIRE(wire.publish(joined,0)==E_INVALIDARG);
                OK(wire.publish(joined,id));REQUIRE(wire.publish(joined,id)==E_INVALIDARG);
                engine.wait([&]{return planes.reusable()&&color.reusable();});
                OK(color.retire());OK(planes.retire());
                std::printf("PASS producer pid=%lu source=%u slot=%d returned Z/MV/color\n",GetCurrentProcessId(),t.source,slot);
                continue;
            }
        }
        if(reader){
            OK(ring.openSlot(d,token,gen,slot,aw,ah,h.config,h.consumer.Get()));
            REQUIRE(ring.at(slot)&&ring.openSlot(d,token,gen,slot,aw,ah,h.config,h.consumer.Get())==E_INVALIDARG);
        }else{
            OK(h.inbox.openNamed(d,token,gen,slot,d->GetAdapterLuid(),aw,ah,h.consumer.Get()));
            OK(h.inbox.openColorNamed(token,gen,slot,d->GetAdapterLuid(),W,H,h.config.colorFormat));
        }
        auto& inbox=reader?*ring.at(slot):h.inbox;
        auto offer=[&]{return inbox.offerDirect(joined,h.config,*feed,e.predicted+20000000);};
        feed->gpu.waiting=t.source;link.published=t.source-1;
        REQUIRE(offer()==E_INVALIDARG);
        link.published=t.source+1;feed->gpu.waiting=t.source+1;
        REQUIRE(offer()==E_INVALIDARG);
        feed->gpu.waiting=t.source;
        link.generation=gen+1;REQUIRE(offer()==E_INVALIDARG);link.generation=gen;
        const bool delay=reader&&late&&!first;
        if(reader){
            auto pick=[&]{return ring.select(*feed,h.config,e.predicted+20000000);};
            feed->gpu.waiting=0;REQUIRE(pick()==E_INVALIDARG);
            feed->gpu.waiting=t.source;
            rcvr::direct::store(tags.pose[slot],rcvr::direct::poseTag(t.source,id+256));
            REQUIRE(pick()==E_INVALIDARG);
            rcvr::direct::store(tags.pose[slot],rcvr::direct::poseTag(t.source,id));
            if(delay){h.ordinal=t.source;h.stall();}
            if(!delay){
                auto prior=ring.primed;
                feed->gpu.waiting=0;
                eventually([&]{ring.prime(*feed,h.config,e.predicted+20000000);return ring.primed==prior+1;});
                host::VendorPacket premature{};
                REQUIRE(!ring.acquire(premature)&&pick()==E_INVALIDARG);
                ring.prime(*feed,h.config,e.predicted+20000000);
                REQUIRE(ring.primed==prior+1);
                feed->gpu.waiting=t.source;
                rcvr::direct::store(tags.pose[slot],rcvr::direct::poseTag(t.source,id+256));
                REQUIRE(pick()==E_INVALIDARG&&!ring.acquire(premature));
                rcvr::direct::store(tags.pose[slot],rcvr::direct::poseTag(t.source,id));
            }
            eventually([&]{auto hr=pick();REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
        }else eventually([&]{auto hr=offer();REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
        if(delay)REQUIRE(inbox.coveragePending()&&inbox.pollCoverage()==E_PENDING);
        else if(reader)eventually([&]{auto hr=inbox.pollCoverage();REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
        else h.finish(true);
        if(display){
            display->present(engine,*feed,e,pre.path,first,delay?&h:nullptr);
            feed->gpu.read=t.source;feed->gpu.waiting=0;
            if(delay){
                REQUIRE(!display->out.generated&&display->source.accepted==1);
                eventually([&]{auto hr=inbox.discardBefore(t.source+1);REQUIRE(hr==S_OK||hr==E_PENDING);return hr==S_OK;});
                REQUIRE(inbox.pollCoverage()==S_FALSE);
                std::puts("PASS late D3D12 coverage, real eyes presented, late source retired without interpolation");
            }
            REQUIRE((reader||(planes.reusable()&&color.reusable()))&&inbox.retiredSource()==t.source&&!inbox.failed());
            if(reader)std::printf("PASS reader pid=%lu source=%u pose=%u private GPU transport\n",GetCurrentProcessId(),t.source,id);
            if(!reader)OK(inbox.close());
            OK(color.retire());OK(planes.retire());
            continue;
        }
        feed->gpu.read=t.source;feed->gpu.waiting=0;
        LoggedPose measured(log,t.at,h.scene);
        VendorPacket pkt{};REQUIRE(h.inbox.acquire(pkt)&&pkt.camera.renderedSeq==t.pose&&
            pkt.completedValue==t.source&&pkt.origin==measured.world[0].origin&&pkt.hasMovement);
        md::Confirmed next{};
        REQUIRE(host::transferVendorPacket(pkt,model,h.config,first?nullptr:&prior,origin,next)==md::Status::ok);
        if(!first)for(unsigned eye=0;eye<2;++eye)REQUIRE(!std::memcmp(
            pkt.atlas.cameras[eye].clipToPrevious,measured.views[eye].toPrevious.v,sizeof(md::Matrix)));
        prior=next;origin=pkt.origin;
        begin();pre.snapshot(list,pkt.atlas.color);z.snapshot(list,pkt.atlas.depth);mv.snapshot(list,pkt.atlas.velocity);
        submit();OK(h.producer->Signal(h.colorReady.Get(),t.source));
        REQUIRE(!planes.reusable()&&!color.reusable()&&h.inbox.close()==E_PENDING);
        eventually([&]{return h.colorReady->GetCompletedValue()==t.source;});
        pre.compare();z.compare();mv.compare();
        auto c=h.inbox.lastCoverage().counts;
        if(sdk)engine.process(pkt,first,pre.path);
        h.inbox.release(pkt.camera.stamp);
        REQUIRE(planes.reusable()&&color.reusable()&&h.inbox.retiredSource()==t.source&&!h.inbox.failed());
        std::printf("PASS %s UE=%u marker=%u raw 4224x2376 R10 + %ux%u Z/MV byte-exact, Z=%u/%u MV=%u/%u, %s\n",
              ub?"UB":"RC",t.ue,t.pose,aw,ah,c.depth[0],c.depth[1],c.motion[0],c.motion[1],first?"warmup":"clip 2x16 exact");
        OK(h.inbox.close());OK(color.retire());OK(planes.retire());
    }
    if(reader)OK(ring.close());
}
}
int wmain(int argc,wchar_t** argv){
#ifdef RCVR_COLOR_FULL_RTX
    if(argc!=12||std::wcscmp(argv[7],L"--one-full-rtx5080-replay")||
       (std::wcscmp(argv[11],L"--present")&&std::wcscmp(argv[11],L"--compare"))||
       (std::wcscmp(argv[1],L"rc")&&std::wcscmp(argv[1],L"ub")))return 64;
    setbuf(stdout,nullptr);
    const Token tokens[]{Token(argv[4]),Token(argv[5])};
    Hardware checked;checked.start(argv[8],argv[9],argv[10]);hardware=&checked;
    std::puts("RTX 5080. One recorded 2112x2376 R10 transition per eye, measured UE cameras, simulated XR.");
    captured(!std::wcscmp(argv[1],L"ub"),argv[2],argv[3],tokens,argv[6],argv[8],
             !std::wcscmp(argv[11],L"--present"),0);
    hardware=nullptr;
#else
    const bool writer=argc==9&&!std::wcscmp(argv[7],L"--writer");
    const bool late=argc==10&&!std::wcscmp(argv[8],L"--late");
    const bool viewer=late||(argc==10&&!std::wcscmp(argv[8],L"--viewer"));
    REQUIRE((argc==7||argc==8||writer||viewer||(argc==9&&!std::wcscmp(argv[8],L"--present")))&&
            (!std::wcscmp(argv[1],L"rc")||!std::wcscmp(argv[1],L"ub")));
    const auto session=writer||viewer?_wtoi64(argv[argc-1]):0;
    REQUIRE((!writer&&!viewer)||session>0);
    const Token tokens[]{Token(argv[4]),Token(argv[5])};
    std::puts("Microsoft WARP. Full game surfaces, measured world. Recorded XR simulator poses, reconstructed AA companion and list receipts.");
    captured(!std::wcscmp(argv[1],L"ub"),argv[2],argv[3],tokens,argv[6],argc>=8&&!writer?argv[7]:nullptr,
             !writer&&argc>=9,session,late);
#endif
    return 0;
}
