#pragma once
#include <cstdint>
#include <cmath>
// Metadata only. Tokens cannot be turned back into GPU resources. A draw with
// a DSV attached doesn't prove that the depth test, depth writes or MV are on.
namespace rcvr::trace {
using Id=uint64_t;
struct Surface {
    Id key=0, generation=0;
    unsigned w=0,h=0,format=0;
    bool inferred=false,readHint=false;
};
struct View { Id key=0; Surface surface{}; bool depth=false; };
template<typename T,unsigned N> struct Map {
    T items[N]{};
    static unsigned hash(Id id){return unsigned(((id ^ (id>>16))*0x9e3779b97f4a7c15ull)>>32);}
    T* slot(Id id,bool insert=false){
        if(!id)return nullptr;
        const unsigned start=hash(id);
        T* free=nullptr;
        for(unsigned n=0;n<12;++n){
            auto& e=items[(start+n)%N];
            if(e.key==id)return &e;
            if(!e.key&&!free)free=&e;
        }
        return insert?free:nullptr;
    }
    void erase(Id id){if(auto* e=slot(id))*e={};}
    template<class Stale> T* reclaim(Id id,Stale stale){
        const unsigned start=hash(id);
        for(unsigned n=0;n<12;++n){
            auto& e=items[(start+n)%N];
            if(stale(e))return &e;
        }
        return nullptr;
    }
};
enum Evidence:unsigned {defaultRT=1, defaultDS=2, unresolvedDS=4, readOnlyHint=8};
struct Hit{
    Surface s{}; Id depth=0;
    unsigned w=0,h=0,slot=0,mrt=0,mask=0,flags=0,rightX=0;
    bool inferred()const{return (flags&(defaultRT|defaultDS|unresolvedDS))!=0;}
    bool same(const Hit& b)const{
        return s.generation==b.s.generation && s.format==b.s.format &&
               depth==b.depth&&w==b.w&&h==b.h&&slot==b.slot&&mrt==b.mrt&&flags==b.flags;
    }
};
template<unsigned N> struct Hits{
    Hit data[N]{}; unsigned count=0;
    bool record(const Hit& h){
        for(unsigned i=0;i<count;++i)
            if(data[i].same(h)){
                auto& row=data[i];
                if(row.rightX&&h.rightX&&row.rightX!=h.rightX){
                    row.rightX=0xffffffffu;row.mask=0;return false;
                }
                if(row.rightX==0xffffffffu)return false;
                if(h.rightX)row.rightX=h.rightX;
                row.mask|=h.mask;return true;
            }
        if(count==N)return false;
        data[count++]=h;
        return true;
    }
};
struct List {
    Id key=0;
    unsigned x=0,w=0,h=0,n=0;
    bool dirty=false,hasDsv=false;
    Surface rt[9]{};
    Hits<64> hits{};
};
struct RawVp { unsigned x=0,y=0,w=0,h=0,n=0; };
struct Stats {
    RawVp vp[40]{};unsigned samples=0;
    unsigned binds=0,unknown=0,draws=0,submits=0,overflows=0,left=0,right=0;
    unsigned defaults=0,stale=0,indirect=0,unknownIndirect=0,mesh=0,multiVP=0,foreign=0;
};
struct Registry {
    Id serial=0;
    Map<Surface,4096> surfaces{};
    Map<View,8192> views{};
    Map<List,512> lists{};
    struct Queue {Id key=0;Hits<192> hits{};};
    Map<Queue,8> queues{};
    Stats stats{};
    Hits<192> observed;
    void surface(Id id,unsigned w,unsigned h,unsigned format){
        surfaces.erase(id);
        if(!id||w<960||h<400||w>16384||h>8192)return;
        if(auto* e=surfaces.slot(id,true))*e={id,++serial,w,h,format};
        else ++stats.overflows;
    }
    void view(Id handle,Id id,unsigned format,bool depth,bool base=true,
              bool inferred=false,bool readHint=false){
        views.erase(handle); // ALL rewrites, including non-candidates and null
        auto* s=surfaces.slot(id);
        if(!handle||!s||!base)return;
        auto* v=views.slot(handle,true);
        // D3D12 has no destroy_resource_view. Recover dead slots only on
        // collision, without scanning the whole descriptor map per free.
        if(!v)v=views.reclaim(handle,[&](const View& item){
            auto* src=surfaces.slot(item.surface.key);
            return !src||src->generation!=item.surface.generation;
        });
        if(v){
            *v={handle,*s,depth};
            v->surface.inferred=inferred;
            v->surface.readHint=readHint;
            if(format)v->surface.format=format;
        }else ++stats.overflows;
    }
    Surface resolve(Id handle,bool depth){
        auto* v=views.slot(handle);
        auto* s=v?surfaces.slot(v->surface.key):nullptr;
        if(s&&s->generation==v->surface.generation&&depth==v->depth){
            if(v->surface.inferred)++stats.defaults;
            return v->surface;
        }
        if(v&&(!s||s->generation!=v->surface.generation)){
            ++stats.stale;
            *v={};
        }
        if(handle)++stats.unknown;
        return {};
    }
    List* list(Id key){
        auto* l=lists.slot(key,true);
        if(!l){++stats.overflows;return nullptr;}
        l->key=key;
        return l;
    }
    void bind(Id cmd,unsigned n,const Id* colors,Id dsv){
        auto* l=list(cmd);
        if(!l)return;
        ++stats.binds;
        l->dirty=true;
        l->n=n<=8&&colors?n:0;
        for(unsigned i=0;i<l->n;++i)l->rt[i]=resolve(colors[i],false);
        l->hasDsv=dsv!=0;
        l->rt[8]=resolve(dsv,true);
    }
    void viewport(Id cmd,float x,float y,float w,float h){
        auto* l=list(cmd);
        if(!l)return;
        l->dirty=true;l->w=0;
        if(x>=0&&x<=16384&&y>=0&&y<8192&&w>440&&w<=16384&&h>390&&h<=8192){
            unsigned i=0;
            for(;i<stats.samples;++i){
                auto& v=stats.vp[i];
                if(v.x==unsigned(x)&&v.y==unsigned(y)&&v.w==unsigned(w)&&v.h==unsigned(h)){++v.n;break;}
            }
            if(i==stats.samples&&i<40)stats.vp[stats.samples++]={unsigned(x),unsigned(y),unsigned(w),unsigned(h),1};
        }
        if(!(x>=0&&x<=8192&&y==0&&w>=480&&w<=8192&&h>=400&&h<=8192))return;
        if(x!=std::floor(x)||(x!=0&&(x<w||x>w+128)))return;
        if(w!=std::floor(w)||h!=std::floor(h))return;
        l->x=unsigned(x);l->w=unsigned(w);l->h=unsigned(h);
    }
    void draw(Id cmd){
        auto* l=lists.slot(cmd);
        if(!l||!l->dirty)return;
        l->dirty=false;
        if(!l->w)return;
        ++stats.draws;
        auto valid=[&](const Surface& s){
            auto* src=surfaces.slot(s.key);
            return src&&s.generation==src->generation&&s.w>=l->w*2&&s.w>=l->w+l->x&&
                s.w<=l->w*2+128&&s.h>=l->h&&s.h<=l->h+128;
        };
        auto& d=l->rt[8];
        const Id depth=valid(d)?d.generation:0;
        const unsigned flags=(l->hasDsv&&!depth?unsigned(unresolvedDS):0u)|
            (depth&&d.inferred?unsigned(defaultDS):0u)|(depth&&d.readHint?unsigned(readOnlyHint):0u);
        for(unsigned i=0;i<=8;++i){
            if(i>=l->n&&i!=8)continue;
            const auto& s=l->rt[i];
            if(!valid(s))continue;
            if(l->x)++stats.right;else ++stats.left;
            const unsigned evidence=flags|(i!=8&&s.inferred?unsigned(defaultRT):0u);
            const Hit item{s,depth,l->w,l->h,i,l->n,l->x?2u:1u,evidence,l->x};
            if(!l->hits.record(item))++stats.overflows;
            observed.record(item);
        }
    }
    void submit(Id q,Id cmd){
        auto* l=lists.slot(cmd);
        if(!l)return;
        ++stats.submits;
        if(l->hits.count){
            if(auto* dest=queues.slot(q,true)){
                dest->key=q;
                for(unsigned i=0;i<l->hits.count;++i)
                    if(!dest->hits.record(l->hits.data[i]))++stats.overflows;
            }else ++stats.overflows;
        }
        lists.erase(cmd);
    }
    void boundary(){
        // Discard in-flight observations too: dropping a pair is preferable
        // to combining halves of two different frames.
        for(auto& q:queues.items)if(q.key){q.key=0;q.hits.count=0;}
        for(auto& l:lists.items)if(l.key)l={};
        stats={};observed.count=0;
    }
    void clearDevice(){
        boundary();
        for(auto& row:surfaces.items)row.key=0;
        for(auto& row:views.items)row.key=0;
    }
};
// Every callback runs under the same lock. Only opaque serial numbers are
// logged, so identically numbered handles in other D3D12 devices are isolated.
struct DeviceTrace {
    Id key=0,deviceSerial=0,chainSerial=0,chain=0,area=0;
    unsigned frame=0,pairs=0;
    bool active=false;
    Registry db{};
    void select(Id swap,Id pixels){
        if(!swap||(chain&&chain!=swap&&pixels<=area))return;
        db.boundary();
        chain=swap;area=pixels;++chainSerial;
        frame=pairs=0;active=true;
    }
    void retire(Id swap){
        if(chain!=swap)return;
        db.boundary();
        chain=area=0;active=false;
    }
    bool accept(Id swap,Id queue){
        if(!chain||!swap||!queue)return false;
        if(chain==swap)return true;
        // An auxiliary Present must never reset the main frame. If the
        // queues coincide, drop the ambiguous submissions conservatively.
        db.queues.erase(queue);
        ++db.stats.foreign;
        return false;
    }
};
template<unsigned N> struct Devices {
    DeviceTrace rows[N]{};
    Id serial=0;
    DeviceTrace* find(Id key){
        if(key)for(auto& row:rows)if(row.key==key)return &row;
        return nullptr;
    }
    DeviceTrace* add(Id key){
        if(!key)return nullptr;
        if(auto* known=find(key))return known;
        for(auto& row:rows)if(!row.key){
            row.key=key;row.deviceSerial=++serial;
            return &row;
        }
        return nullptr;
    }
    void remove(Id key){
        if(auto* row=find(key)){
            row->db.clearDevice();
            row->chain=row->area=row->key=0;
            row->active=false;
        }
    }
    bool sampling()const{
        for(auto& row:rows)if(row.key&&row.active)return true;
        return false;
    }
};
}
