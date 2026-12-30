#pragma once
#include "vendor_scene.hpp"
#include "vendor_pose.hpp"
#include "../vendors/metadata/final_color.hpp"
#include "../direct/protocol.hpp"

namespace host {
namespace fcDirect=rcvr::fg::metadata::final_color;
// A completed pair may reach the two consumers in either order. The Direct
// marker is published only after the D3D12 row-copy fence. Do not equate its
// low byte, UE frame, or CPU recording order with the shared ordinal.
struct DirectVendorFrame {
    using Selection=familyPasses::Selection;
    using Pair=rcvr::fg::metadata::CameraPair;
    using World=rcvr::fg::metadata::world::Sample;
    using Report=fcDirect::Report;
    using Prediction=fcDirect::Prediction;
    struct Copies {
        familyPasses::Ticket depth{},motion{};
        Prediction color{};
        uint64_t queue{},postResource{};
        bool complete{},replayed{},verifiedMotion{},hudExcluded{};
    };
    Selection selection{};
    Pair cameras{};
    World world[2]{};
    uint64_t finalSerial{},session{};
    uint32_t width{},height{},format{};
    float deltaMs{};
    bool cut{};
    // Only the producer can compare native queue identities. Strip them
    // before exporting. All other identifiers here must be local ordinals.
    static bool seal(uint64_t token,const Selection& p,const Pair& views,const World (&observed)[2],
                     const Copies& copied,const Report& r,float ms,bool cameraCut,DirectVendorFrame& out)noexcept{
        out={};
        if(!token||!views.matches(p)||!r.frame.same(p.z.frame)||!r.matches(copied.color)||
           !r.resource||r.queue!=p.queue||r.queue!=copied.queue||r.resource!=copied.postResource||
           !r.anchor||r.pairs!=1||r.anchor>=r.left||r.left>=r.right||r.right>=r.edge||
           !copied.complete||copied.replayed||!copied.verifiedMotion||!copied.hudExcluded||
           !p.z.same(copied.depth)||!p.mv.same(copied.motion)||!std::isfinite(ms)||ms<=0||ms>100||
           r.resource==p.z.serial||r.resource==p.mv.serial||r.resource==p.rgb.serial||
           r.width!=4224||r.height!=2376||r.format!=DXGI_FORMAT_R10G10B10A2_UNORM)return false;
        if(observed[0].origin!=observed[1].origin||observed[0].hasMovement!=observed[1].hasMovement)return false;
        for(unsigned k=0;k<2;k++){
            if(std::memcmp(&observed[k].observation,&views.eyes[k],sizeof(views.eyes[k])))return false;
        }
        out.selection=p;out.selection.queue=1; // local equality token, not a handle
        out.cameras=views;out.world[0]=observed[0];out.world[1]=observed[1];
        out.finalSerial=r.resource;out.session=token;out.width=r.width;out.height=r.height;out.format=r.format;
        out.deltaMs=ms;out.cut=cameraCut;
        return true;
    }
    template<class DirectStream>
    HRESULT join(const DirectStream& stream,const rcvr::amd::Config& cfg,VendorScene& result)const noexcept{
        result={};
        const auto f=selection.z.frame;
        if(!session||stream.token<=0||session!=uint64_t(stream.token)||stream.generation<=0||
           f.generation!=uint64_t(stream.generation)||f.source>0x7fffffffu||!finalSerial||
           !cameras.matches(selection)||selection.queue!=1||width!=cfg.display.width*2||height!=cfg.display.height||
           format!=unsigned(cfg.colorFormat)||!std::isfinite(deltaMs)||deltaMs<=0||deltaMs>100)return E_INVALIDARG;
        const auto seq=stream.familyPose(LONG64(f.source));
        if(!seq)return E_PENDING;
        const auto frame=cameras.eyes[0].frame;
        auto fill=[&](familyPasses::Ticket t,unsigned mask){
            return familyPasses::Receipt{t,selection.queue,f.generation,f.source,seq,frame,mask,true,false};
        };
        result.frame=f;result.passes=selection;
        result.z=fill(selection.z,0);result.mv=fill(selection.mv,0); // coverage is measured on the consumer
        result.rgb=fill(selection.rgb,3);
        result.color.stamp={f.generation,f.source};
        result.color.sequence=seq;result.color.sceneFrame=frame;
        result.color.hudless=true;result.color.eyes=3;
        result.deltaMs=deltaMs;result.cut=cut;result.verifiedMotion=true;
        return S_OK;
    }
};
static_assert(std::is_trivially_copyable_v<DirectVendorFrame>);
}
