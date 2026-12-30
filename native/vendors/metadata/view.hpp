#pragma once
// Read only explicitly named fields from an owned, completed CBV snapshot.
// No external-memory lookup, inferred field offsets or fallback jitter.
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>

namespace rcvr::fg::metadata {
struct Matrix { float v[4][4]{}; };
struct Region { uint32_t x{},y{},width{},height{}; };
struct View {
    Matrix projection{},projectionNoAA{},toPrevious{},toPreviousAA{};
    float jitter[4]{}; // NDC xy now, zw previous
    float jitterPx[2]{};
    Region region{};
    uint32_t frame{}; // UE FrameNumber, not an OpenXR or host sequence
};
struct Layout {
    enum Field { projection, projectionNoAA, toPrevious, toPreviousAA, jitter, region, frame, origin, size, count };
    struct Slot { uint32_t offset{},bytes{}; bool columnMajor{}; };
    Slot slots[count]{};
    uint32_t bytes{},reg{},space{};
    bool valid()const noexcept {
        if(!bytes||bytes>65536||(!slots[region].bytes&&(!slots[origin].bytes||!slots[size].bytes)))return false;
        for(unsigned i=0;i<count;++i){
            const auto& a=slots[i];
            if(!a.bytes&&(i==region||i==origin||i==size))continue;
            unsigned expected=i<jitter?64u:i==frame?4u:16u;
            if(a.bytes!=expected||a.bytes>bytes||a.offset>bytes-a.bytes||
               a.offset%(i==frame?4u:16u)||(a.columnMajor&&i>=jitter))return false;
            for(unsigned j=0;j<i;++j){
                const auto& b=slots[j];
                if(b.bytes&&a.offset<b.offset+b.bytes&&b.offset<a.offset+a.bytes)return false;
            }
        }
        return true;
    }
};
static_assert(sizeof(Region)==16&&sizeof(Matrix)==64);

inline bool equal(float x,float y,float tolerance=0.00002f) noexcept {
    return std::isfinite(x)&&std::isfinite(y)&&std::abs(x-y)<=tolerance*(1.f+std::abs(y));
}
inline bool validRegion(const Region& r) noexcept {
    return r.width>=64&&r.height>=64&&r.width<=8192&&r.height<=8192&&
           r.x<=16384-r.width&&r.y<=8192-r.height;
}
inline bool validProjection(const View& v) noexcept {
    if(!validRegion(v.region)||!(v.projectionNoAA.v[0][0]>0.f&&v.projectionNoAA.v[1][1]>0.f&&
      v.projectionNoAA.v[3][2]>0.f&&equal(v.projectionNoAA.v[2][3],1.f)&&
      equal(v.projectionNoAA.v[3][3],0.f)))return false;
    for(unsigned i=0;i<4;++i){
        if(!std::isfinite(v.jitter[i])||std::abs(v.jitter[i])>2.001f/(i%2?v.region.height:v.region.width))return false;
        for(unsigned j=0;j<4;++j){
            const float delta=i==2&&j<2?v.jitter[j]:0.f;
            const float extent=j?float(v.region.height):float(v.region.width);
            if(!equal(v.projection.v[i][j]-v.projectionNoAA.v[i][j],delta,
                      i==2&&j<2?.001f/extent:1.e-6f))return false;
            // Row-vector convention: inverse current jitter * ClipToPrevClip * previous jitter.
            auto unjitter=[&](unsigned col){
                return v.toPrevious.v[i][col]-(i==3?v.jitter[0]*v.toPrevious.v[0][col]
                                                     +v.jitter[1]*v.toPrevious.v[1][col]:0.f);
            };
            const float expected=unjitter(j)+(j<2?v.jitter[j+2]*unjitter(3):0.f);
            if(!equal(v.toPreviousAA.v[i][j],expected))return false;
        }
    }
    // Reject singular history even if both transform fields are zero or duplicate.
    double m[4][4]{};
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)m[i][j]=v.toPrevious.v[i][j];
    for(unsigned i=0;i<4;++i){
        unsigned pivot=i;
        for(unsigned r=i+1;r<4;++r)if(std::abs(m[r][i])>std::abs(m[pivot][i]))pivot=r;
        if(!std::isfinite(m[pivot][i])||std::abs(m[pivot][i])<1.e-8)return false;
        if(pivot!=i)for(unsigned j=i;j<4;++j){auto a=m[pivot][j];m[pivot][j]=m[i][j];m[i][j]=a;}
        for(unsigned r=i+1;r<4;++r){
            double t=m[r][i]/m[i][i];
            for(unsigned j=i;j<4;++j)m[r][j]-=t*m[i][j];
        }
    }
    return true;
}
inline bool decode(const Layout& l,const void* bytes,size_t size,const Region& expected,View& result) noexcept {
    result={};
    if(!bytes||!l.valid()||size<l.bytes||!validRegion(expected))return false;
    View v{};
    auto fetch=[&](unsigned i,void* out){
        std::memcpy(out,static_cast<const unsigned char*>(bytes)+l.slots[i].offset,l.slots[i].bytes);
    };
    v.region=expected;
    if(l.slots[Layout::region].bytes)fetch(Layout::region,&v.region);
    if(std::memcmp(&v.region,&expected,sizeof(Region)))return false;
    if(l.slots[Layout::origin].bytes){
        float xy[4]{};
        fetch(Layout::origin,xy);
        if(xy[0]!=float(expected.x)||xy[1]!=float(expected.y))return false;
    }
    if(l.slots[Layout::size].bytes){
        float wh[4]{};
        fetch(Layout::size,wh);
        if(wh[0]!=float(expected.width)||wh[1]!=float(expected.height)||
           !equal(wh[2]*wh[0],1.f)||!equal(wh[3]*wh[1],1.f))return false;
    }
    fetch(Layout::frame,&v.frame);fetch(Layout::jitter,v.jitter);
    Matrix* matrices[]{&v.projection,&v.projectionNoAA,&v.toPrevious,&v.toPreviousAA};
    for(unsigned i=0;i<4;++i){
        Matrix p{};
        fetch(i,&p);
        for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)
            matrices[i]->v[r][c]=l.slots[i].columnMajor?p.v[c][r]:p.v[r][c];
    }
    if(!validProjection(v))return false;
    v.jitterPx[0]=v.jitter[0]*(.5f*v.region.width);
    v.jitterPx[1]=v.jitter[1]*(-.5f*v.region.height);
    result=v;
    return true;
}
// Check continuity separately from the external generation and pose tags.
// Reject a paired draw if its two views disagree on a frame or overlap.
inline bool coherent(const View (&now)[2],const View* previous=nullptr) noexcept {
    auto& a=now[0].region;auto& b=now[1].region;
    if(!validProjection(now[0])||!validProjection(now[1])||now[0].frame!=now[1].frame||
       a.width!=b.width||a.height!=b.height||a.y!=b.y||a.x+a.width>b.x)return false;
    if(previous)for(unsigned i=0;i<2;++i){
        auto& p=previous[i];auto& n=now[i];
        if(!validProjection(p)||uint32_t(n.frame-p.frame)!=1u||
           std::memcmp(&n.region,&p.region,sizeof(Region)))return false;
        for(unsigned j=0;j<2;++j)if(!equal(n.jitter[j+2],p.jitter[j],1.e-7f))return false;
    }
    return true;
}
} // namespace rcvr::fg::metadata
