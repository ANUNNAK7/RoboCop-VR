#pragma once
#include "engine/runtime.hpp"
#include "timeline.hpp"

// One thread (the D3D11 immediate context owner). A previous projection
// remains valid on the normal swapchain, never overwritten by interpolation.
namespace rcvr::fg {
class XrRoute {
    engine::Runtime* runtime_{};
    Timeline timeline_{};
    Stamp pending_{};
    uint64_t seq_{};
    XrTime sample_{};
    bool cut_{},drop_{},disabled_{},emptyResult_{};
    ID3D11Texture2D* lease_{};
    XrSpace space_{};
    XrSwapchain chain_{};
    XrCompositionLayerProjection projected_{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView views_[2]{};
    bool readable(bool wanted){
        if(!runtime_||!pending_.source)return false;
        if(emptyResult_){emptyResult_=false;pending_={};return false;}
        drop_|=!wanted;
        if(!lease_){
            HRESULT hr=runtime_->poll(pending_,lease_,!drop_);
            if(hr==E_PENDING)return false;
            if(hr!=S_OK||!lease_){
                if(hr!=S_FALSE)disabled_=true;
                pending_={};lease_=nullptr;return false;
            }
        }
        if(drop_){release();return false;}
        return true;
    }
    void release(){
        if(lease_&&runtime_->finish()!=S_OK)disabled_=true;
        lease_=nullptr;pending_={};
    }
    static bool valid(const XrCompositionLayerProjection* normal){
        if(!normal||normal->type!=XR_TYPE_COMPOSITION_LAYER_PROJECTION||!normal->space||
           normal->viewCount!=2||normal->next||!normal->views)return false;
        auto& a=normal->views[0];auto& b=normal->views[1];
        if(!a.subImage.swapchain||a.subImage.swapchain!=b.subImage.swapchain)return false;
        for(unsigned i=0;i<2;++i){
            auto& v=normal->views[i];
            auto& r=v.subImage.imageRect;
            if(v.type!=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW||v.next||v.subImage.imageArrayIndex||
                r.offset.x<0||r.offset.y<0||r.extent.width<=0||r.extent.height<=0)return false;
        }
        return int64_t(a.subImage.imageRect.offset.x)+a.subImage.imageRect.extent.width<=b.subImage.imageRect.offset.x;
    }
    bool fits(const XrCompositionLayerProjection* p)const{
        D3D11_TEXTURE2D_DESC d{};lease_->GetDesc(&d);
        if(!d.Width||d.Width%2||!d.Height||d.ArraySize!=1||d.SampleDesc.Count!=1)return false;
        for(unsigned i=0;i<2;++i){
            auto& r=p->views[i].subImage.imageRect;
            if(unsigned(r.offset.x)<i*d.Width/2||
                uint64_t(r.offset.x)+r.extent.width>(i+1)*d.Width/2||
                uint64_t(r.offset.y)+r.extent.height>d.Height)return false;
        }
        return true;
    }
public:
    XrRoute()=default;
    XrRoute(const XrRoute&)=delete;
    XrRoute& operator=(const XrRoute&)=delete;
    // The owner must keep Runtime alive until after detach or destruction.
    ~XrRoute(){if(lease_)release();}
    void attach(engine::Runtime* runtime){
        if(pending_.source){
            readable(false);
            if(runtime==runtime_&&pending_.source){
                // Avoid abandoning a submitted job when reusing the same
                // runtime. Drain it on the next ticks before accepting input.
                timeline_.reset();space_=nullptr;chain_=nullptr;return;
            }
        }
        runtime_=runtime;disabled_=false;space_=nullptr;chain_=nullptr;
        timeline_.reset();pending_={};drop_=emptyResult_=false;
    }
    bool available()const{return runtime_&&!disabled_&&!pending_.source;}
    // Called after submit succeeds, including the first (warmup) pair.
    // source identifies the render; seq identifies the exact tracked pose.
    bool track(uint64_t generation,uint64_t source,uint64_t poseSeq,XrTime time,bool cut){
        if(!available()||!generation||!source||!poseSeq||time<=0)return false;
        pending_={generation,source};seq_=poseSeq;sample_=time;cut_=cut;drop_=false;
        return true;
    }
    HRESULT pollReady(){
        if(emptyResult_)return S_FALSE;
        if(!pending_.source||!runtime_)return E_UNEXPECTED;
        auto stamp=pending_;
        if(readable(true))return S_OK;
        if(disabled_)return E_FAIL;
        if(pending_.source)return E_PENDING;
        pending_=stamp;emptyResult_=true;return S_FALSE;
    }
    void cancel(){
        timeline_.reset();space_=nullptr;chain_=nullptr;
        if(pending_.source)readable(false);
    }
    template<class Write>
    const XrCompositionLayerProjection* tick(XrTime tickTime,XrDuration period,
        uint64_t generation,uint64_t poseSeq,XrTime poseSample,
        const XrCompositionLayerProjection* normal,bool updated,bool gameplay,Write write){
        if(!runtime_||disabled_||!gameplay||!valid(normal)||!generation){cancel();return normal;}
        auto sw=normal->views[0].subImage.swapchain;
        const bool changed=space_!=normal->space||chain_!=sw;
        if(changed)timeline_.reset();
        space_=normal->space;chain_=sw;
        if(!updated){
            if(pending_.source&&(drop_||pending_.generation!=generation||sample_<=poseSample))readable(false);
            timeline_.choose(tickTime,period,nullptr,0,0);
            return normal;
        }
        if(!pending_.source||drop_||pending_.generation!=generation||seq_!=poseSeq||sample_!=poseSample){
            if(pending_.source&&(drop_||pending_.generation!=generation||sample_<=poseSample))readable(false);
            timeline_.reset();return normal;
        }
        auto tag=pending_;
        TimedViews newest{generation,tag.source,poseSample};
        for(unsigned i=0;i<2;++i){
            auto& view=normal->views[i];
            newest.eye[i]={XR_TYPE_VIEW,nullptr,view.pose,view.fov};
        }
        bool ready=readable(!cut_&&!changed);
        auto pick=timeline_.choose(tickTime,period,&newest,ready?generation:0,ready?tag.source:0,true,cut_);
        if(!ready){if(pending_.source)drop_=true;return normal;}
        XrSwapchain output{};
        if(pick.kind==Selection::Kind::intermediate&&fits(normal)){
            try{output=write(lease_);}catch(...){release();timeline_.reset();throw;}
        }
        release();
        if(disabled_||!output||output==sw){
            if(pick.kind==Selection::Kind::intermediate)timeline_.reset();
            return normal;
        }
        projected_=*normal;projected_.views=views_;
        for(unsigned i=0;i<2;++i){
            views_[i]=normal->views[i];
            views_[i].pose=pick.views.eye[i].pose;
            views_[i].fov=pick.views.eye[i].fov;
            views_[i].subImage.swapchain=output;
        }
        return &projected_;
    }
};
}
