#pragma once
#include "view.hpp"
#include "passes.hpp"
#include <type_traits>

// Owned snapshot for one submitted stereo draw. The queue is checked
// locally and never carried across the process boundary. A caller must
// independently associate the real output and pose identifiers.
namespace rcvr::fg::metadata {
struct CameraPair {
    passes::Frame frame{};
    uint64_t serial[3]{};
    uint32_t ticket[3]{};
    View eyes[2]{};

    bool matches(const passes::Selection& scene)const noexcept{
        if(!passes::validSelection(scene)||!frame.same(scene.z.frame)||!coherent(eyes))return false;
        const passes::Ticket* expected[]={&scene.z,&scene.mv,&scene.rgb};
        for(unsigned i=0;i<3;++i)
            if(serial[i]!=expected[i]->serial||ticket[i]!=expected[i]->index)return false;
        for(unsigned i=0;i<2;++i){
            const auto& v=eyes[i];
            const auto& r=v.region;
            if(r.x!=i*scene.scene.x||r.y||r.width!=scene.scene.width||r.height!=scene.scene.height||
               !equal(v.jitterPx[0],v.jitter[0]*(.5f*r.width),1.e-6f)||
               !equal(v.jitterPx[1],v.jitter[1]*(-.5f*r.height),1.e-6f))return false;
        }
        return true;
    }
};
static_assert(std::is_trivially_copyable_v<CameraPair>);
[[nodiscard]] inline bool capturePair(const passes::Selection& selection,
                                     passes::Frame current,const View (&v)[2],
                                     const uint64_t (&submissions)[2],
                                     unsigned mask,bool duplicated,CameraPair& result)noexcept{
    result={};
    if(mask!=3||duplicated||submissions[0]!=selection.queue||submissions[1]!=selection.queue)return false;
    CameraPair pair{current,{selection.z.serial,selection.mv.serial,selection.rgb.serial},
        {selection.z.index,selection.mv.index,selection.rgb.index},{v[0],v[1]}};
    if(!pair.matches(selection))return false;
    result=pair;
    return true;
}
}
