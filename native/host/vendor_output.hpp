#pragma once
#include "stereo_feed.hpp"
#include "../vendors/xr_route.hpp"

namespace host {
// QA-only. The producer owns the two API devices, validated copies and the
// runtime. Never pass an unfenced game allocation or a reused pose marker.
struct VendorInput
#ifdef RCVR_VENDOR_FG
    : StereoFeed::SelectionObserver
#endif
{
    rcvr::fg::engine::Runtime& runtime;
    rcvr::fg::XrRoute route;
    explicit VendorInput(rcvr::fg::engine::Runtime& engine):runtime(engine){route.attach(&engine);}
    virtual ~VendorInput(){route.cancel();}
    // Called on the XR thread with a selected, unreleased Direct ordinal.
    virtual void pollSource(const StereoFeed& feed,XrTime now)=0;
    virtual void suspend(){route.cancel();}
    HRESULT enqueue(const rcvr::fg::Atlas& a,uint64_t poseSeq,XrTime sampled,
                    ID3D12Fence* ready,uint64_t signalled){
        if(!poseSeq||sampled<=0||!ready||!signalled||!a.hudless||!a.verifiedMotion)return E_INVALIDARG;
        if(!route.available()||!runtime.ready())return E_PENDING;
        const auto hr=runtime.submit(a,ready,signalled);
        if(hr!=S_OK)return hr;
        const auto id=a.stamps[0];
        return route.track(id.generation,id.source,poseSeq,sampled,a.cut)?S_OK:E_UNEXPECTED;
    }
};
struct VendorOutput {
    Theater middle;
    unsigned generated{};
    void prepare(XR& x,Theater& normal,unsigned width,unsigned height){
        auto& fx=middle.blit;
        fx.neural=normal.blit.neural;fx.familyDetail=normal.blit.familyDetail;
        fx.temporalEnabled=false;
        fx.prepareStereo(x.gfx,width,height);
        middle.screen.make(x,width,height,false);
    }
    bool present(XR& x,Theater& screen,GpuTimer& timer,VendorInput& input,const StereoFeed& feed,
                 XrTime time,XrDuration period,bool updated,const XrCompositionLayerBaseHeader*& layer){
        const auto* normal=&feed.projection;
        if(!layer||layer!=reinterpret_cast<const XrCompositionLayerBaseHeader*>(normal)||
           !screen.screen.chain||normal->space!=x.local||normal->views!=feed.views||
           feed.views[0].subImage.swapchain!=screen.screen.chain){
            input.route.cancel();return false;
        }
        const auto* selected=input.route.tick(time,period,uint64_t(feed.gpu.generation),feed.familyLast,
            feed.history.submitted,normal,updated,true,[&](ID3D11Texture2D* texture)->XrSwapchain {
                D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
                if(desc.Width!=screen.screen.w||desc.Height!=screen.screen.h||
                   middle.screen.w!=desc.Width||middle.screen.h!=desc.Height)return nullptr;
                XrRect2Di crop[2]{feed.views[0].subImage.imageRect,feed.views[1].subImage.imageRect};
                auto region=StereoFeed::region(crop,int(desc.Width),int(desc.Height));
                return middle.copy(x,timer,texture,&desc,&region)?middle.screen.chain:nullptr;
            });
        if(selected==normal)return false;
        layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(selected);
        ++generated;return true;
    }
};
}
