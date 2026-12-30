#pragma once
#include "trace.hpp"
namespace rcvr::trace {
enum class Op:unsigned { transition,copy,region,resolve,clear,wholeDest,regionDest,partial };
struct Change {
    Id generation{};
    Op op{};
    unsigned before{},after{},sub{},n{};
};
struct Flow {
    Change entries[48]{};
    unsigned length{},over{};
    void add(Change x){
        if(!x.generation)return;
        for(unsigned i=0;i<length;++i){
            auto& e=entries[i];
            if(e.generation==x.generation&&e.op==x.op&&e.before==x.before&&e.after==x.after&&e.sub==x.sub){
                e.n+=x.n;return;
            }
        }
        if(length==48){++over;return;}
        entries[length++]=x;
    }
    void merge(const Flow& other){
        for(unsigned i=0;i<other.length;++i)add(other.entries[i]);
        over+=other.over;
    }
};
struct Flows {
    struct Batch {Id key{};Flow flow{};};
    Map<Batch,512> lists;
    Map<Batch,8> queues;
    unsigned over{};
    void record(Id list,const Surface* s,Op op,unsigned before=0,unsigned after=0,unsigned sub=0){
        if(!s||s->w<1600||s->h<850||(s->w!=2824&&s->w!=4224&&s->w!=2816))return;
        auto* b=lists.slot(list,true);
        if(!b){++over;return;}
        b->key=list;b->flow.add({s->generation,op,before,after,sub,1});
    }
    void finish(Id q,Id list){
        if(auto* b=lists.slot(list)){
            if(auto* dst=queues.slot(q,true)){dst->key=q;dst->flow.merge(b->flow);}
            else ++over;
            lists.erase(list);
        }
    }
    void boundary(){
        for(auto& row:lists.items)if(row.key)row={};
        for(auto& row:queues.items)if(row.key)row={};
        over=0;
    }
};
}
