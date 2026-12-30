// Diagnostic read of named view constants only. All maps and callbacks under
// the same lock as the trace. Observe an existing CPU upload mapping only while
// live. Do not query resources, call Map, or look up a virtual GPU address.
namespace camera {
using Stage=api::shader_stage;
struct Root {Id key{},device{};struct Entry{uint32_t reg{},space{},visibility{};} entries[64]{};};
struct Shader {Id key{},device{},signature{};md::Layout layout{};unsigned visibility{};md::world::Layout world{};};
struct Upload {Id key{},device{},length{},generation{};const unsigned char* mapping{};bool rejected{};};
struct Range {Id buffer{},offset{},generation{};};
struct Bound {Id key{},pipeline{},signature{};Range ranges[64]{};};
Map<Root,256> roots{};
Map<Shader,16384> pipelines{};
Map<Upload,4096> uploads{};
Map<Bound,512> bound{};
Id nextBinding{};
struct Audit {
    unsigned binds{},known{},mapped{},push{},onScene{},pso{},slot{},live{},reads{},matches{},bad{},multiple{};
    md::View eyes[2]{};unsigned mask{};
    md::world::Sample world[2]{};unsigned worldMask{};
    Id list[2]{},submitted[2]{};
} audit{};
md::View previous[2]{};
bool previousOK{};
unsigned mapped{},defined{},registered{};
void shader(Id device,Id sig,Id pipe,unsigned stage,const md::Layout& l,const md::world::Layout& wc){
    if(!sig||!pipe||!l.valid()||stage==D3D12_SHVER_COMPUTE_SHADER)return;
    const unsigned visibility=unsigned(stage==D3D12_SHVER_PIXEL_SHADER?Stage::pixel:Stage::vertex);
    Lock lock;
    auto* s=pipelines.slot(pipe,true);
    if(!s)return;
    if(s->key&&s->visibility==unsigned(Stage::vertex))return;
    if(!s->key)++registered;
    *s={pipe,device,sig,l,visibility,wc};
}
void deleteShader(Dev*,api::pipeline p){Lock lock;pipelines.erase(p.handle);}
void signature(Dev* d,uint32_t count,const api::pipeline_layout_param* params,api::pipeline_layout sig){
    Lock lock;
    roots.erase(sig.handle);
    if(!params||!count||count>128||!sig.handle)return;
    Root r{sig.handle,id(d)};
    using Kind=api::pipeline_layout_param_type;
    for(unsigned i=0;i<count&&i<64;++i){
        const auto& p=params[i];
        const api::descriptor_range* q=nullptr;
        if(p.type==Kind::push_descriptors)q=&p.push_descriptors;
        if(p.type==Kind::push_descriptors_with_ranges_and_flags&&p.descriptor_table_with_flags.count==1)
            q=p.descriptor_table_with_flags.ranges;
        if(!q||q->type!=api::descriptor_type::constant_buffer||q->count!=1||q->binding)continue;
        r.entries[i]={q->dx_register_index,q->dx_register_space,unsigned(q->visibility)};
    }
    if(auto* dst=roots.slot(r.key,true)){*dst=r;++defined;}
}
void deleteRoot(Dev*,api::pipeline_layout s){Lock lock;roots.erase(s.handle);}
void buffer(Dev* d,api::resource r,const api::resource_desc& desc){
    uploads.erase(r.handle);
    if(desc.type!=api::resource_type::buffer||desc.heap!=api::memory_heap::upload||desc.buffer.size<1024)return;
    if(auto* entry=uploads.slot(r.handle,true))*entry={r.handle,id(d),desc.buffer.size,++nextBinding};
}
void map(Dev* d,api::resource r,uint64_t offset,uint64_t bytes,api::map_access,void** data){
    Lock lock;
    if(auto* e=uploads.slot(r.handle)){
        if(offset||bytes<e->length||e->mapping||e->device!=id(d)||!data||!*data||e->rejected){
            e->mapping=nullptr;e->rejected=true;return;
        }
        e->mapping=static_cast<const unsigned char*>(*data);e->generation=++nextBinding;++mapped;
    }
}
void unmap(Dev*,api::resource r){
    Lock lock;
    if(auto* e=uploads.slot(r.handle)){e->mapping=nullptr;e->generation=++nextBinding;}
}
void bind(Cmd* c,api::pipeline_stage,api::pipeline p){
    if(!armed)return;
    Lock lock;
    if(auto* b=bound.slot(id(c),true)){b->key=id(c);b->pipeline=p.handle;}
}
void push(Cmd* c,Stage stages,api::pipeline_layout sig,uint32_t root,const api::descriptor_table_update& u){
    if(!armed||stages!=Stage::all_graphics||root>=64)return;
    Lock lock;
    auto* b=bound.slot(id(c),true);
    if(!b)return;
    if(b->signature!=sig.handle)*b={id(c),b->pipeline,sig.handle};
    auto& range=b->ranges[root];range={};
    if(u.type!=api::descriptor_type::constant_buffer||!u.descriptors||u.count!=1||u.binding)return;
    ++audit.push;
    const auto& v=*static_cast<const api::buffer_range*>(u.descriptors);
    auto* e=uploads.slot(v.buffer.handle);
    if(!e||!e->mapping||e->rejected||(v.offset%256)||v.offset>=e->length)return;
    ++audit.mapped;
    range={v.buffer.handle,v.offset,e->generation};
}
void draw(Registry& db,Id list){
    if(!armed||audit.reads>=48||audit.multiple)return;
    auto* t=devices.find(dev);
    if(!t||&t->db!=&db||t->frame!=frame.at||t->chain!=chain)return;
    const auto* l=db.lists.slot(list);
    if(!l||l->w!=hint.width||l->h!=hint.height||(l->x&&l->x!=hint.x)||!l->hasDsv||
        l->rt[8].generation!=hint.depth||l->rt[8].inferred||
        l->n!=(hint.layout==Layout::sixTargets?6u:5u))return;
    const unsigned eye=l->x?1:0;
    if(audit.mask&(1u<<eye))return;
    ++audit.onScene;
    const auto* b=bound.slot(list);if(!b)return;
    const auto* p=pipelines.slot(b->pipeline);
    ++audit.binds;
    if(!p||p->device!=dev)return;
    ++audit.known;
    if(p->signature!=b->signature)return;
    ++audit.pso;
    const auto* r=roots.slot(b->signature);if(!r||r->device!=dev)return;
    const auto& layout=p->layout;
    const Range* selected=nullptr;
    for(unsigned i=0;i<64;++i){
        const auto& e=r->entries[i];
        if(!(e.visibility&p->visibility)||e.reg!=layout.reg||e.space!=layout.space)continue;
        if(selected)return;
        selected=&b->ranges[i];
    }
    if(!selected)return;
    ++audit.slot;
    auto* src=uploads.slot(selected->buffer);
    if(!src||src->device!=dev||!src->mapping||src->rejected||src->generation!=selected->generation||
       selected->offset>=src->length||layout.bytes>src->length-selected->offset)return;
    ++audit.live;
    // The mapping is valid until Unmap or resource destruction. Consume only
    // reflected fields for the current draw. The decoded values are copied.
    md::Region region{l->x,0,l->w,l->h};
    auto* addr=src->mapping+selected->offset;
    ++audit.reads;
    md::View v{};
    if(!md::decode(layout,addr,layout.bytes,region,v)){
        ++audit.bad;
        if(audit.bad==1&&layout.slots[md::Layout::region].bytes){
            md::Region actual{};std::memcpy(&actual,addr+layout.slots[md::Layout::region].offset,16);
            char line[180];
            std::snprintf(line,sizeof(line),"RCVR_RECT f=%u wanted=%ux%u+%u actual=%ux%u+%u+%u",frame.at,
               l->w,l->h,l->x,actual.width,actual.height,actual.x,actual.y);
            log::message(log::level::info,line);
        }
        return;
    }
    if(md::world::decode(p->world,addr,layout.bytes,v,audit.world[eye]))audit.worldMask|=1u<<eye;
    ++audit.matches;audit.eyes[eye]=v;audit.list[eye]=list;audit.mask|=1u<<eye;
}
void submitted(Id list,Id q){
    for(unsigned i=0;i<2;++i)if(audit.list[i]==list){
        if(audit.submitted[i])++audit.multiple;
        audit.submitted[i]=q;
    }
}
void reset(Id list){
    bound.erase(list);
    for(unsigned i=0;i<2;++i)if(audit.list[i]==list){
        if(!audit.submitted[i])++audit.multiple;
        audit.list[i]=0;
    }
}
void finish(const pp::Selection& scene){
    auto& a=audit;
    md::CameraPair pair{};
    bool ok=md::capturePair(scene,frame,a.eyes,a.submitted,a.mask,a.multiple!=0,pair);
    bool next=ok&&previousOK&&md::coherent(a.eyes,previous);
    char line[500]{};
    std::snprintf(line,sizeof(line),"RCVR_VIEW f=%u defs=%u/%u/%u pushed=%u mapped=%u draws=%u binds=%u known=%u pso=%u slot=%u live=%u reads=%u bad=%u mask=%u dup=%u coherent=%u consecutive=%u",
        frame.at,registered,defined,mapped,a.push,a.mapped,a.onScene,a.binds,a.known,a.pso,a.slot,a.live,a.reads,a.bad,a.mask,a.multiple,unsigned(ok),unsigned(next));
    log::message(log::level::info,line);
    for(unsigned eye=0;eye<2;++eye)if(a.mask&(1u<<eye)){
        auto& v=a.eyes[eye];
        std::snprintf(line,sizeof(line),"RCVR_CAMERA f=%u eye=%u ue=%u jitter=%.7g,%.7g prev=%.7g,%.7g proj=%.7g,%.7g near=%.7g clip=%.7g,%.7g,%.7g",
            frame.at,eye,v.frame,v.jitterPx[0],v.jitterPx[1],v.jitter[2],v.jitter[3],v.projectionNoAA.v[0][0],
            v.projectionNoAA.v[1][1],v.projectionNoAA.v[3][2],v.toPrevious.v[2][0],v.toPrevious.v[2][1],v.toPrevious.v[3][0]);
        log::message(log::level::info,line);
        if(ok)previous[eye]=pair.eyes[eye];
        if(a.worldMask&(1u<<eye)){
            const auto& w=a.world[eye];
            std::snprintf(line,sizeof(line),"RCVR_RIG f=%u eye=%u ue=%u origin=%u pos=%.15g,%.15g,%.15g right=%.9g,%.9g,%.9g up=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g motion=%u,%.9g,%.9g,%.9g",
                frame.at,eye,v.frame,unsigned(w.origin),w.position[0],w.position[1],w.position[2],
                w.axis[0][0],w.axis[0][1],w.axis[0][2],w.axis[1][0],w.axis[1][1],w.axis[1][2],w.axis[2][0],w.axis[2][1],w.axis[2][2],unsigned(w.hasMovement),w.movement[0],w.movement[1],w.movement[2]);
            log::message(log::level::info,line);
        }
        if(ok){
            const auto& m=v.toPrevious.v;
            std::snprintf(line,sizeof(line),"RCVR_CLIP f=%u eye=%u ue=%u m=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
                frame.at,eye,v.frame,m[0][0],m[0][1],m[0][2],m[0][3],m[1][0],m[1][1],m[1][2],m[1][3],
                m[2][0],m[2][1],m[2][2],m[2][3],m[3][0],m[3][1],m[3][2],m[3][3]);
            log::message(log::level::info,line);
        }
    }
    previousOK=ok;
    a={};
}
#define CAMERA_EVENTS(P) P(init_pipeline_layout,signature) P(destroy_pipeline_layout,deleteRoot) P(destroy_pipeline,deleteShader) P(map_buffer_region,map) P(unmap_buffer_region,unmap) P(push_descriptors,push) P(bind_pipeline,bind)
void events(bool add){
#define TOGGLE(e,cb) if(add)reshade::register_event<reshade::addon_event::e>(cb);else reshade::unregister_event<reshade::addon_event::e>(cb);
    CAMERA_EVENTS(TOGGLE)
#undef TOGGLE
}
#undef CAMERA_EVENTS
}
