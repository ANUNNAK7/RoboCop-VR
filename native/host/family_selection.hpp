#pragma once
#include "marker.hpp"

namespace host::direct_detail {
// A pair produced from the next available pose need not have the next
// consecutive ID. Some input samples never reach a UE render. The slot,
// pose ID and submission time below always belong to the same image.
struct SelectionWindow {
    const ViewHistory* history=nullptr;
    LONG64 generation=0;
    XrTime sample=0,delivered=0;
    XrDuration period=0;
    std::uint32_t shown=0;

    bool active()const noexcept {
        if(!history||!shown||!generation||!history->submitted||period<6000000||period>18000000||
           delivered<=0||sample<=delivered||sample-delivered>2*period+period/4)return false;
        const auto& prior=history->entries[shown&255u];
        return prior.seq==shown&&prior.predicted==history->submitted&&prior.predicted<=delivered;
    }
    bool accepts(int earlier,int newer)const noexcept {
        if(!active()||earlier<0||earlier>255||newer<0||newer>255||earlier==newer)return false;
        const auto* a=history->get(earlier,sample);
        const auto* b=history->get(newer,sample);
        if(!a||!b||(a->seq&255u)!=unsigned(earlier)||(b->seq&255u)!=unsigned(newer))return false;
        if(a->seq<=shown||a->seq-shown>2||b->seq<=a->seq||b->seq-a->seq>2)return false;
        return sample-a->predicted<=4*period+1500000&&a->predicted<b->predicted&&
               b->predicted-a->predicted<=3*period;
    }
};
}
