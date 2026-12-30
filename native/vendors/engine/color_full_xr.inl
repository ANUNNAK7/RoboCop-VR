// Run the live Family input/output branches, with the XR loader replaced by
// the same swapchain validator as the HD test. We wait only in the fixture.
// The display clock advances independently of software rasterization time.
namespace replayXR {
constexpr unsigned W=2112,H=2376;
constexpr XrDuration interval=13888889;
#include "xr_display.inl"
struct Show {
    Display display;
    host::Theater screen;
    host::VendorOutput out;
    host::GpuTimer timer;
    host::FamilyVendorInput source;
    XrTime firstSample{};
    XrView previous[2]{};
    Show(FullFI& engine,Harness& h,host::StereoFeed& feed,host::FamilyVendorInput::Provider& inbox)
        :display(engine.receiver.Get()),source(engine.runtime,inbox,h.config){
        auto& x=display.x;
        screen.screen.make(x,2*W,H,false);
        out.prepare(x,screen,2*W,H);
        REQUIRE(display.original==screen.screen.chain&&display.middle==out.middle.screen.chain&&display.middle!=display.original);
        feed.projection.space=x.local;feed.projection.views=feed.views;feed.projection.viewCount=2;
        feed.displayPeriod=interval;
    }
    void present(FullFI& engine,host::StereoFeed& feed,const host::PairInfo& sample,const std::wstring& path,bool first,
                 Harness* delayed=nullptr){
        if(first)firstSample=sample.predicted;
        const auto dt=sample.predicted-firstSample;
        const bool longFrame=!first&&dt>=interval*3/2&&dt<=interval*5/2;
        const bool gap=longFrame&&!delayed;
        REQUIRE(first||longFrame||(dt>0&&dt<interval*3/2));
        REQUIRE(!delayed||longFrame);
        auto& x=display.x;
        feed.observer=&source;
        feed.pollSelected(sample.predicted+20000000);
        feed.pollSelected(sample.predicted+20000000);
        feed.observer=nullptr;
        // The coverage fence was deliberately held for both nonblocking
        // polls. Release the software queue before any normal XR work.
        if(delayed)delayed->resume();
        REQUIRE(!source.rejected&&!source.late&&source.accepted==unsigned(1+gap));
        REQUIRE(source.fast==unsigned(!longFrame&&!first));
        if(first||gap){
            HRESULT hr=E_PENDING;
            engine.wait([&]{hr=source.route.pollReady();return hr!=E_PENDING;});
            REQUIRE(hr==(first?S_FALSE:S_OK));
        }
        feed.familyLast=sample.seq;feed.history.submitted=sample.predicted;
        for(int i=0;i<2;++i){
            auto& view=feed.views[i];
            view.pose=sample.eyes[i].pose;view.fov=sample.eyes[i].fov;
            view.subImage={display.original,host::cropEye(i,2*W,H,sample.crop[i]),0};
        }
        auto* raw=_wfopen(path.c_str(),L"rb");REQUIRE(raw);
        host::tests::Pixels normal(2*W*H);
        REQUIRE(std::fread(normal.data(),4,normal.size(),raw)==normal.size()&&std::fgetc(raw)==EOF&&!std::fclose(raw));
        for(auto& c:normal)c=0xff000000u|((c>>2)&255u)|(((c>>12)&255u)<<8)|(((c>>22)&255u)<<16);
        // Keep one spare display tick between simulated arrival and the pose.
        // On a gap the last real endpoint follows the interpolated projection.
        for(int endpoint=0;endpoint<=(gap?1:0);++endpoint){
            display.next=first?firstSample+2*interval:display.previous+interval;
            display.expectMiddle=gap&&!endpoint;
            XrCompositionLayerProjectionView expected[]{feed.views[0],feed.views[1]};
            if(display.expectMiddle)for(int i=0;i<2;++i){
                auto& pose=expected[i].pose;
                const auto& a=previous[i].pose;
                auto& b=pose.position;
                b={(a.position.x+b.x)*.5f,(a.position.y+b.y)*.5f,(a.position.z+b.z)*.5f};
                // Recorded test views use a fixed head orientation.
                const auto& q=a.orientation;const auto& t=pose.orientation;
                REQUIRE(std::abs(q.x*t.x+q.y*t.y+q.z*t.z+q.w*t.w)>0.999999f);
            }
            display.reference=expected;
            host::Period period(x);
            if(!endpoint)screen.screen.draw([&](host::Surface&,ID3D11Texture2D* dst){
                x.gfx.context->UpdateSubresource(dst,0,nullptr,normal.data(),2*W*4,0);
            });
            const auto* layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&feed.projection);
            bool made=out.present(x,screen,timer,source,feed,period.state.predictedDisplayTime,
                                  period.state.predictedDisplayPeriod,!endpoint,layer);
            REQUIRE(made==display.expectMiddle&&source.route.available());
            REQUIRE(period.end(layer)==XR_SUCCESS);
            display.reference=nullptr;
            REQUIRE(images(display.original).released==(first?1u:2u)&&images(display.middle).released==display.generated);
            REQUIRE(host::tests::read(x.gfx,images(display.original).last())==normal);
            if(made){
                auto mid=host::tests::read(x.gfx,images(display.middle).last());
                for(unsigned eye=0;eye<2;++eye){
                    unsigned changed{},lit{};
                    uint64_t same{},cross{};
                    for(unsigned y=0;y<H;++y)for(unsigned col=0;col<W;++col){
                        const auto i=y*2*W+eye*W+col,j=y*2*W+(1-eye)*W+col;
                        auto rgb=mid[i]&0xffffffu;
                        changed+=rgb!=(normal[i]&0xffffffu);lit+=rgb!=0;
                        for(int shift:{0,8,16}){
                            auto channel=[&](uint32_t t){return int((t>>shift)&255);};
                            same+=std::abs(channel(rgb)-channel(normal[i]));
                            cross+=std::abs(channel(rgb)-channel(normal[j]));
                        }
                    }
                    REQUIRE(lit>W*H/3&&changed>W*H/100&&same<cross);
                    std::printf("XR %ux%u eye=%u lit=%u changed=%u same=%.3f other=%.3f\n",W,H,eye,lit,changed,same/(3.*W*H),cross/(3.*W*H));
                }
            }
        }
        for(int eye=0;eye<2;++eye)previous[eye]=sample.eyes[eye];
        engine.wait([&]{return source.collect();});
        if(!first){
            REQUIRE(display.ends==2u+gap&&out.generated==unsigned(gap)&&display.generated==out.generated);
            source.suspend();
            HRESULT hr{};engine.wait([&]{hr=engine.runtime.shutdown();return hr!=E_PENDING;});engine.result(hr);
            std::printf("PASS simulated OpenXR R10 to sRGB, %u xrEndFrame, %u midpoint, %u skipped fast, 2 unchanged real pairs\n",
                        display.ends,display.generated,source.fast);
        }
    }
};
}
