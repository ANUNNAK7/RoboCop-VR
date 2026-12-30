#pragma once
#include <cmath>
#include <cstdint>
#include "../vendor/openxr/openxr.h"

namespace rcvr::fg {
// Policy only, no xrEndFrame calls. Inputs reference real frames after
// FamilyOptics::crop. Generation changes on resize, reference space or mode
// change. Source ordinal is an actual render ID, not an OpenXR poll counter.
struct TimedViews {
    uint64_t generation{},source{};
    XrTime sample{};
    XrView eye[2]{};
};
struct Selection {
    enum class Kind { noChange, real, intermediate };
    Kind kind{Kind::noChange};
    TimedViews views{};
};
class Timeline {
    TimedViews lastReal{},pending{};
    XrTime lastTick{},shownAt{};
    static bool middle(const XrView& a,const XrView& b,XrView& dst){
        if(a.type!=XR_TYPE_VIEW||b.type!=XR_TYPE_VIEW||a.next||b.next)return false;
        auto& f=a.fov;auto& g=b.fov;
        if(!(f.angleLeft<0&&f.angleRight>0&&f.angleUp>0&&f.angleDown<0&&
             std::abs(f.angleLeft-g.angleLeft)<.0001f&&std::abs(f.angleRight-g.angleRight)<.0001f&&
             std::abs(f.angleUp-g.angleUp)<.0001f&&std::abs(f.angleDown-g.angleDown)<.0001f))return false;
        auto& p=a.pose.position;auto& q=b.pose.position;
        const float dx=p.x-q.x,dy=p.y-q.y,dz=p.z-q.z;
        if(!(dx*dx+dy*dy+dz*dz<=.04f*.04f))return false;
        auto& u=a.pose.orientation;auto& v=b.pose.orientation;
        auto dot=[](XrQuaternionf l,XrQuaternionf r){
            return l.x*r.x+l.y*r.y+l.z*r.z+l.w*r.w;
        };
        float cosine=dot(u,v);
        if(!(std::abs(dot(u,u)-1)<.0001f&&std::abs(dot(v,v)-1)<.0001f&&
            std::abs(cosine)>=.9994f))return false;
        float sign=cosine<0?-1.f:1.f;
        XrQuaternionf m{u.x+sign*v.x,u.y+sign*v.y,u.z+sign*v.z,u.w+sign*v.w};
        float k=1.f/std::sqrt(dot(m,m));
        dst=b;
        dst.pose.orientation={m.x*k,m.y*k,m.z*k,m.w*k};
        dst.pose.position={(p.x+q.x)*.5f,(p.y+q.y)*.5f,(p.z+q.z)*.5f};
        return true;
    }
public:
    void reset(){*this=Timeline{};}
    // Caller retains the right endpoint for exactly one tick if a midpoint
    // is chosen. A newer real frame takes precedence, even if the vendor pair
    // for the pending frame only became available on this poll.
    Selection choose(XrTime tick,XrDuration period,const TimedViews* newest,
                     uint64_t readyGeneration,uint64_t readySource,bool gameplay=true,bool cut=false){
        if(tick<=lastTick||period<6000000||period>20000000||!gameplay){reset();return {};}
        if(cut||tick-lastTick>3*period)reset();
        lastTick=tick;
        if(newest&&(!newest->source||!newest->generation||newest->sample<=0||newest->sample>tick)){
            reset();return {};
        }
        if(newest&&lastReal.generation!=newest->generation){lastReal={};pending={};}
        if(newest&&newest->source<=lastReal.source)newest=nullptr;
        auto real=[&](TimedViews value){
            pending={};
            if(value.sample<=lastReal.sample||tick-value.sample>175000000)return Selection{};
            lastReal=value;shownAt=tick;
            return Selection{Selection::Kind::real,value};
        };
        if(pending.source){
            if(newest&&newest->source>pending.source)return real(*newest);
            return real(pending);
        }
        if(!newest)return {};
        XrDuration interval=newest->sample-lastReal.sample;
        if(!lastReal.source||lastReal.source+1!=newest->source||
           readyGeneration!=newest->generation||readySource!=newest->source||
           interval<period*3/2||interval>period*5/2||
           tick-shownAt>period*5/2||tick-newest->sample>period*4)return real(*newest);
        auto midpoint=*newest;
        midpoint.sample=lastReal.sample+interval/2;
        for(unsigned i=0;i<2;++i)
            if(!middle(lastReal.eye[i],newest->eye[i],midpoint.eye[i]))return real(*newest);
        pending=*newest;
        return {Selection::Kind::intermediate,midpoint};
    }
};
}
