#pragma once
#include "../vendors/metadata/family.hpp"
#include "../vendors/metadata/camera_pair.hpp"
#include "../vendors/metadata/coverage.hpp"
#include "../vendors/nvidia/motion.hpp"

namespace host {
namespace familyPasses=rcvr::fg::metadata::passes;

// CPU receipts accompany private, already fenced planes. A raw scene color
// observation authenticates the scene, but cannot double as the display
// image: a separately finished, HUD-less copy from this scene is required.
struct VendorScene {
    familyPasses::Frame frame{};
    familyPasses::Selection passes{};
    rcvr::fg::metadata::coverage::Report coverage{};
    familyPasses::Receipt z{},mv{},rgb{};
    rcvr::fg::metadata::Evidence views{};
    rcvr::fg::optics::Frame pose{};
    struct FinishedColor {
        rcvr::amd::Texture image{};
        rcvr::fg::Stamp stamp{};
        uint32_t sceneFrame{},sequence{};
        unsigned eyes{};
        bool hudless{};
    } color;
    float deltaMs{};
    bool cut{},verifiedMotion{};

    // Do not infer the full sequence from the byte in the Family marker.
    // The host subsequently resolves it against its bounded pose history.
    [[nodiscard]] bool bindCameras(const rcvr::fg::metadata::CameraPair& pair)noexcept{
        views={};
        if(!pair.matches(passes)||!pair.frame.same(frame)||!pose.renderedSeq||
           color.sequence!=pose.renderedSeq||color.sceneFrame!=pair.eyes[0].frame||
           !pose.stamp.matches(color.stamp)||frame.generation!=pose.stamp.generation||
           frame.source!=pose.stamp.source)return false;
        const familyPasses::Receipt* receipt[]{&z,&mv,&rgb};
        const familyPasses::Ticket* tickets[]{&passes.z,&passes.mv,&passes.rgb};
        for(unsigned i=0;i<3;++i){
            const auto& r=*receipt[i];
            if(!r.ticket.same(*tickets[i])||r.queue!=passes.queue||r.replayed||
               r.generation!=frame.generation||r.source!=frame.source||
               r.poseSequence!=pose.renderedSeq||r.sceneFrame!=color.sceneFrame)return false;
        }
        views.sceneFrame=color.sceneFrame;
        for(unsigned i=0;i<2;++i){
            views.poseSequence[i]=pose.renderedSeq;
            views.stamps[i]=pose.stamp;
            views.eyes[i]=pair.eyes[i];
        }
        return true;
    }

    HRESULT assemble(const rcvr::amd::Config& cfg,rcvr::fg::Atlas& output)const {
        using namespace familyPasses;
        output={};
        const auto token=pose.stamp;
        if(!token.source||!token.generation||!token.matches(color.stamp)||
           token.source!=frame.source||token.generation!=frame.generation||
           !pose.renderedSeq||color.sequence!=pose.renderedSeq||color.sceneFrame!=views.sceneFrame||
           !color.hudless||color.eyes!=3||!verifiedMotion||!std::isfinite(deltaMs)||deltaMs<=0||deltaMs>100)
            return E_INVALIDARG;
        auto good=confirm(passes,frame,pose.renderedSeq,views.sceneFrame,z,mv,rgb);
        if(good==Result::notReady)return E_PENDING;
        if(good!=Result::ok)return E_INVALIDARG;
        auto sample=coverage;
        if(!sample.frame.same(frame)||sample.reason!=rcvr::fg::metadata::coverage::Reason::clear||
           rcvr::fg::metadata::coverage::evaluate(sample)!=rcvr::fg::metadata::coverage::Reason::clear||
           sample.depthEyes!=z.eyes||sample.motionEyes!=mv.eyes)return E_INVALIDARG;
        const auto& scene=passes.scene;
        const auto& d=color.image.desc;
        const bool rc=scene.layout==rcvr::trace::Layout::sixTargets;
        if(!rcvr::fg::metadata::coherent(views.eyes)||
           (rc?scene.atlasWidth!=2824:scene.atlasWidth!=4224)||
           scene.width!=cfg.render.width||scene.height!=cfg.render.height||
           d.Width!=2ull*cfg.display.width||d.Height!=cfg.display.height||
           d.Format!=cfg.colorFormat||color.image.state!=D3D12_RESOURCE_STATE_COPY_SOURCE||
           (d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&d.Format!=DXGI_FORMAT_R10G10B10A2_UNORM))
            return E_INVALIDARG;
        rcvr::fg::Atlas a{};
        if(!rcvr::nvidia::rawRegions(a,cfg,scene.atlasWidth,scene.atlasHeight,scene.x))return E_INVALIDARG;
        for(unsigned i=0;i<2;++i){
            const auto& r=views.eyes[i].region;
            const auto& p=a.regions[i];
            if(views.poseSequence[i]!=pose.renderedSeq||!token.matches(views.stamps[i])||
               views.eyes[i].frame!=views.sceneFrame||
               r.x!=p.x||r.y!=p.y||r.width!=p.width||r.height!=p.height)return E_INVALIDARG;
        }
        a.stamps[0]=color.stamp;a.stamps[1]={z.generation,z.source};a.stamps[2]={mv.generation,mv.source};
        a.color=color.image;
        a.deltaMs=deltaMs;a.cut=cut||passes.reset;
        a.hudless=true;a.verifiedMotion=true;
        output=a;
        return S_OK;
    }
};
} // namespace host
