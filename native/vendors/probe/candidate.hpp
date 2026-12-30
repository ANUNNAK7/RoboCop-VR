#pragma once
#include "trace.hpp"
namespace rcvr::trace {
enum class Layout { none, sixTargets, separateVelocity };
// Recognize an observed GBuffer arrangement rather than just a format.
// Never a GPU handle, and not sufficient evidence to mark motion verified.
struct Candidate {
    Id depth{},motion{},color{};
    unsigned x{},width{},height{},atlasWidth{},atlasHeight{};
    Layout layout{};
    bool ambiguous=false;
    explicit operator bool()const{return depth&&motion&&color&&!ambiguous;}
};
template<unsigned N>
Candidate detect(const Hits<N>& frame){
    Candidate out{};
    for(unsigned n=0;n<frame.count;++n){
        const auto& m=frame.data[n];
        if(m.mask!=3||!m.depth||m.s.format!=11||!m.s.generation||m.inferred()||
           m.rightX<m.w||m.rightX>m.s.w||m.w>m.s.w-m.rightX||!m.w||!m.h||m.h>m.s.h)continue;
        const bool six=m.slot==4&&m.mrt==6;
        if(!six&&!(m.slot==1&&m.mrt==2))continue;
        unsigned full=six?6:5;
        bool depth=false,alsoSingle=false;
        Id color=0;
        for(unsigned j=0;j<frame.count;++j){
            const auto& t=frame.data[j];
            if(t.mask!=3||t.depth!=m.depth||t.inferred()||
               t.w!=m.w||t.h!=m.h||t.rightX!=m.rightX||t.s.w!=m.s.w||t.s.h!=m.s.h)continue;
            if(t.mrt==full&&t.slot==8&&t.s.generation==m.depth&&t.s.format==20)depth=true;
            if(t.mrt==1&&t.slot==0&&t.s.generation==m.s.generation&&t.s.format==11)alsoSingle=true;
            if(t.mrt==full&&t.slot==0&&t.s.format==(six?10u:26u)){
                if(color&&color!=t.s.generation){out.ambiguous=true;return out;}
                color=t.s.generation;
            }
        }
        if(!depth||!color||(!six&&!alsoSingle)||color==m.depth||
           color==m.s.generation||m.s.generation==m.depth)continue;
        if(out&&(out.depth!=m.depth||out.color!=color||out.motion!=m.s.generation||
           out.width!=m.w||out.height!=m.h||out.x!=m.rightX)){
            out.ambiguous=true;return out;
        }
        out={m.depth,m.s.generation,color,m.rightX,m.w,m.h,m.s.w,m.s.h,
             six?Layout::sixTargets:Layout::separateVelocity,false};
    }
    return out;
}
inline Candidate uniqueQueue(const Registry& db){
    if(db.stats.overflows||db.stats.foreign)return {};
    Candidate out{};
    for(const auto& row:db.queues.items)if(row.key){
        auto found=detect(row.hits);
        if(found.ambiguous||(found&&out)){out.ambiguous=true;return out;}
        if(found)out=found;
    }
    return out;
}
}
