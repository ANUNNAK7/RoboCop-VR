#pragma once
// Included inside eyes::detail. Observe only the metadata supplied by ReShade.
// No view resolution, resource acquisition, transitions, maps, copies or fences.
struct TargetProbe {
    struct Bucket {
        unsigned w=0,h=0,format=0,kind=0,born=0,live=0,peak=0,writes=0,reads=0,cycles=0;
    };
    struct Item {
        uint64_t id=0;unsigned slot=0;bool written=false;
        const void* last=nullptr;
        unsigned l=0,r=0,nearby[2]{};
    };
    static constexpr unsigned limit=32;
    Bucket groups[limit]{};
    Item items[128]{};
    unsigned used=0,dropped=0;
    static unsigned category(const api::resource_desc& d,unsigned size) noexcept {
        if(!size||d.type!=api::resource_type::texture_2d||d.texture.samples!=1||
           d.texture.depth_or_layers>2||!d.texture.depth_or_layers)return 0;
        const unsigned w=size>>16,h=size&65535,x=d.texture.width,y=d.texture.height;
        // UE pools can round up both views to the same aligned allocation.
        if(x*2<w||y*2<h||x>w+128||y>h+128||
           (d.usage&Usage::shader_resource)==Usage::undefined)return 0;
        if((d.usage&Usage::depth_stencil)!=Usage::undefined)return 1;
        if((d.usage&(Usage::render_target|Usage::unordered_access))==Usage::undefined)return 0;
        const auto f=unsigned(d.texture.format);
        if((f>=33&&f<=38)||(f>=15&&f<=18))return 2;
        if(f>=9&&f<=14)return 3; // RGBA16 can also be scene colour or a GBuffer.
        return 0;
    }
    // UE can close the GBuffer and the eye in separate command lists.
    // Attribute their order only within one submitted queue and Present.
    // These are numeric identities, never retained API objects.
    struct Bits {
        uint64_t word[2]{};
        void set(unsigned i){word[i>>6]|=uint64_t(1)<<(i&63);}
        void clear(unsigned i){word[i>>6]&=~(uint64_t(1)<<(i&63));}
        bool test(unsigned i)const{return (word[i>>6]>>(i&63))&1;}
    };
    struct Batch {const void* cmd=nullptr;Bits rt;unsigned ends=0;};
    struct Pending {const void* queue=nullptr;Bits rt;};
    Batch batches[192]{};
    Pending pending[8]{};
    unsigned over=0,ambiguous=0,closed[2]{};
    Batch* batch(const void* cmd) noexcept {
        if(!cmd)return nullptr;
        Batch* first=nullptr;
        for(auto& row:batches){
            if(row.cmd==cmd)return &row;
            if(!row.cmd&&!first)first=&row;
        }
        if(!first){++over;return nullptr;}
        first->cmd=cmd;
        return first;
    }
    void submit(const void* q,const void* cmd) noexcept {
        if(!q||!cmd)return;
        Batch* list=nullptr;
        for(auto& b:batches)if(b.cmd==cmd){list=&b;break;}
        if(!list)return;
        Pending* dst=nullptr;
        for(auto& p:pending){
            if(p.queue==q){dst=&p;break;}
            if(!p.queue&&!dst)dst=&p;
        }
        if(!dst){++over;return;}
        dst->queue=q;
        for(unsigned j=0;j<2;++j)dst->rt.word[j]|=list->rt.word[j];
        const unsigned ends=list->ends;
        if(!ends)return;
        if(ends==1||ends==2){
            const auto eye=ends-1;
            ++closed[eye];
            for(unsigned i=0;i<128;++i)if(dst->rt.test(i)&&items[i].id)++items[i].nearby[eye];
        }else ++ambiguous;
        dst->rt={};
    }
    void present() noexcept {for(auto& p:pending)p={};}
    void remove(uint64_t id) noexcept {
        if(id)for(auto& it:items)if(it.id==id){
            unsigned i=unsigned(&it-items);
            for(auto& row:batches)row.rt.clear(i);
            for(auto& row:pending)row.rt.clear(i);
            --groups[it.slot].live;it={};return;
        }
    }
    void init(uint64_t id,const api::resource_desc& d,unsigned kind) noexcept {
        if(!id||!kind)return;
        remove(id);
        unsigned i=0;
        for(;i<used;++i){
            const auto& g=groups[i];
            if(g.w==d.texture.width&&g.h==d.texture.height&&g.kind==kind&&g.format==unsigned(d.texture.format))break;
        }
        if(i==limit){++dropped;return;}
        if(i==used)groups[used++]={d.texture.width,d.texture.height,unsigned(d.texture.format),kind};
        for(auto& it:items)if(!it.id){
            it={id,i,false};auto& g=groups[i];++g.born;++g.live;
            if(g.peak<g.live)g.peak=g.live;
            return;
        }
        ++dropped;
    }
    // Count complete write/read cycles that precede an eye's final
    // colour transition in the SAME command list. Recording order is
    // not execution order. This never grants permission to sample.
    void resetList(const void* cmd) noexcept {
        if(cmd)for(auto& row:batches)if(row.cmd==cmd){row={};break;}
        if(cmd)for(auto& it:items)if(it.last==cmd)it.last=nullptr;
    }
    void closeEye(const void* cmd,unsigned eye) noexcept {
        if(!cmd||eye>1)return;
        if(auto* row=batch(cmd))row->ends|=1u<<eye;
        for(auto& it:items)if(it.last==cmd){
            if(eye)++it.r;else ++it.l;
            it.last=nullptr;
        }
    }
    void observe(uint64_t id,Usage after,const void* cmd=nullptr) noexcept {
        if(!id)return;
        for(auto& it:items)if(it.id==id){
            auto& g=groups[it.slot];
            if((after&(Usage::render_target|Usage::depth_stencil_write|Usage::unordered_access))!=Usage::undefined){
                if(auto* row=batch(cmd))row->rt.set(unsigned(&it-items));
                it.written=true;it.last=nullptr;++g.writes;
            }
            if((after&Usage::shader_resource)!=Usage::undefined){
                ++g.reads;
                if(it.written){it.written=false;it.last=cmd;++g.cycles;}
            }
            return;
        }
    }
    void report(unsigned w,unsigned h) const noexcept {
        char line[360];
        std::snprintf(line,sizeof(line),"RCVR auxiliary %ux%u groups=%u overflow=%u queue=%u/%u mixed=%u lost=%u metadata only",w,h,used,dropped,closed[0],closed[1],ambiguous,over);
        reshade::log::message(reshade::log::level::info,line);
        for(unsigned i=0;i<used;++i){
            auto& g=groups[i];
            unsigned l=0,r=0,both=0,ql=0,qr=0,shared=0,maxL=0,maxR=0;
            for(const auto& it:items)if(it.id&&it.slot==i){
                // Filter out one-time clears. Track whether the SAME
                // allocation recurs for both, not just its format.
                const unsigned a=it.nearby[0],b=it.nearby[1];
                if(a>maxL)maxL=a;
                if(b>maxR)maxR=b;
                if(a>=8&&b>=8)++shared;
                else if(a>=8&&!b)++ql;
                else if(b>=8&&!a)++qr;
                if(it.l>=8&&it.r>=8)++both;
                else if(it.l>=8&&!it.r)++l;
                else if(it.r>=8&&!it.l)++r;
            }
            std::snprintf(line,sizeof(line),"RCVR auxiliary %s %ux%u format=%u created=%u peak=%u live=%u writes=%u reads=%u cycles=%u sameList L/R/both=%u/%u/%u submitted=%u/%u/%u peakLR=%u/%u",
                g.kind==1?"depth":g.kind==2?"RG":"RGBA",g.w,g.h,g.format,g.born,g.peak,g.live,g.writes,g.reads,g.cycles,l,r,both,ql,qr,shared,maxL,maxR);
            reshade::log::message(reshade::log::level::info,line);
        }
    }
};
inline TargetProbe auxiliary;
inline std::atomic<bool> inspectAuxiliary{false};
inline std::atomic<uint64_t> auxiliaryMask{0};
