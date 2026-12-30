#pragma once
#include "common.hpp"
namespace host {

struct Samples {
    std::array<double,512> value{};
    int count=0;
    void push(double ms){if(count<int(value.size())&&ms>=0&&std::isfinite(ms))value[count++]=ms;}
    double p95(){
        if(!count)return -1;
        int n=(95*count+99)/100-1;
        std::nth_element(value.begin(),value.begin()+n,value.begin()+count);
        return value[n];
    }
};

// Count intervals between *real*, visible stereo deliveries. xrEndFrame
// can run at the panel rate even while the game is missing every other slot.
struct PairPacing {
    Samples gaps;
    unsigned longGaps=0;
    double worst=0;
    void push(XrDuration delta,XrDuration period){
        if(delta<=0||period<=0||gaps.count>=int(gaps.value.size()))return;
        const double ms=double(delta)*1e-6;
        gaps.push(ms);
        worst=std::max(worst,ms);
        if(delta>period+period/2)++longGaps;
    }
    void clear(){gaps.count=0;longGaps=0;worst=0;}
};

// Query one in four submissions. Never wait for the GPU, not even when a
// previous result is still unavailable by the next turn of the ring.
struct GpuTimer {
    struct Slot {
        Com<ID3D11Query> disjoint,begin,end;
        bool pending=false;
    };
    Slot ring[5];
    UINT frame=0,index=0;
    bool enabled=false,active=false;
    Samples ms;
    void init(Graphics& g){
        for(auto& s:ring){
            D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            if(FAILED(g.device->CreateQuery(&d,s.disjoint.put())))return;
            d.Query=D3D11_QUERY_TIMESTAMP;
            if(FAILED(g.device->CreateQuery(&d,s.begin.put()))||FAILED(g.device->CreateQuery(&d,s.end.put())))return;
        }
        enabled=true;
    }
    void start(Graphics& g){
        if(!enabled||(frame++%4))return;
        auto& s=ring[index];
        auto* ctx=g.context.p;
        if(s.pending){
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
            UINT64 a=0,b=0;
            constexpr auto flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
            if(ctx->GetData(s.disjoint.p,&d,sizeof d,flags)!=S_OK||
               ctx->GetData(s.begin.p,&a,sizeof a,flags)!=S_OK||
               ctx->GetData(s.end.p,&b,sizeof b,flags)!=S_OK)return;
            if(!d.Disjoint&&d.Frequency&&b>=a)ms.push(double(b-a)*1000/d.Frequency);
        }
        s.pending=false;
        ctx->Begin(s.disjoint.p);ctx->End(s.begin.p);
        active=true;
    }
    void stop(Graphics& g){
        if(!active)return;
        auto& s=ring[index];
        g.context->End(s.end.p);g.context->End(s.disjoint.p);
        active=false;s.pending=true;index=(index+1)%5;
    }
};
}
