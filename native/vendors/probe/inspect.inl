// Read-only exercise of the submitting queue and names retained in public
// ReShade pipeline descriptors. No shader blob leaves an event. Optional
// SDK diagnostics sample reflected constants on existing live upload maps.
namespace shot {
namespace pp=rcvr::fg::metadata::passes;
using Hook=void(WINAPI*)(Cmd*,ID3D12GraphicsCommandList*,ID3D12Device*,UINT,const D3D12_RESOURCE_BARRIER*);
using Reg=BOOL(WINAPI*)(Hook,BOOL);
Reg reg{};
std::atomic<unsigned> shaders{},rdef{},stats{},hasJitter{},hasMatrix{},dxil{};
std::atomic<bool> armed{};
pp::Filter filter{};
pp::Frame frame{};
Candidate hint{};
Id dev{},chain{},serial{};
struct Recording {Id key{},epoch{};};
Map<Recording,1024> lists{};
unsigned remaining{};
#include "final_color.inl"
#if defined(RCVR_VENDOR_LIVE)
#include "live.inl"
#elif defined(RCVR_RAW_DIRECTORY)
#include "pack.inl"
#endif
#ifdef RCVR_AUDIT_DXC
namespace md=rcvr::fg::metadata;
namespace dx=md::dxil;
std::atomic<HMODULE> compiler{};
std::atomic<bool> tried{};
std::atomic<unsigned> samples{},layouts{};
void startReflection(){
    if(tried.exchange(true))return;
    // The test builder pins the signed SDK file. No load in AddonInit / DllMain.
    compiler=LoadLibraryExW(RCVR_AUDIT_DXC,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    log::message(log::level::info,compiler.load()?"RCVR_DXC ready":"RCVR_DXC unavailable");
}
#include "camera.inl"
void sample(const api::shader_desc& desc,api::pipeline_subobject_type kind,Id device,Id sig,Id pipe){
    using P=api::pipeline_subobject_type;
    auto h=compiler.load();
    if(!h||kind==P::compute_shader||samples.load()>=12288)return;
    const auto index=samples.fetch_add(1);if(index>=12288)return;
    const auto stage=kind==P::pixel_shader?D3D12_SHVER_PIXEL_SHADER:
        kind==P::vertex_shader?D3D12_SHVER_VERTEX_SHADER:D3D12_SHVER_COMPUTE_SHADER;
    md::Layout layout{};dx::Report r{};md::world::Layout w{};
    const auto ok=dx::read(dx::factory(h),desc.code,desc.code_size,stage,layout,&r,&w);
    if(ok){++layouts;camera::shader(device,sig,pipe,stage,layout,w);}
    if(ok&&layouts.load()<=4){
        char names[2048]{};
        md::world::format(w,names,sizeof(names));
        log::message(log::level::info,names);
    }
    if(index>=16)return;
    char line[480]{};
    int n=std::snprintf(line,sizeof(line),"RCVR_DXC sample=%u stage=%u status=%u hr=%08x slot=%u space=%u bytes=%u vars=%u nested=%u fields=%x used=%x bad=%x",
        index,unsigned(stage),unsigned(r.status),unsigned(r.hr),r.slot,r.space,r.bytes,r.variables,r.nested,r.fields,r.used,r.bad);
    for(unsigned i=0;i<md::Layout::count&&n>0&&size_t(n)+45<sizeof(line);++i){
        if(!(r.fields&(1u<<i)))continue;
        const auto& t=r.type[i];
        n+=std::snprintf(line+n,sizeof(line)-size_t(n)," %u=%u/%u/%u/%u/%ux%u",i,t.offset,t.size,t.kind,t.scalar,t.rows,t.cols);
    }
    log::message(log::level::info,line);
}
#endif
void pipeline(Dev* d,api::pipeline_layout signature,uint32_t count,const api::pipeline_subobject* s,api::pipeline pipe){
    (void)signature;(void)pipe;
    if(!d||!s||count>256||d->get_api()!=api::device_api::d3d12)return;
    // In particular the 5.2 shaders can have bit-packed DXIL names.
    // Select all pipelines with scene MRT counts, without a string filter.
    bool scene=false;
    for(unsigned i=0;i<count;++i)if(s[i].type==api::pipeline_subobject_type::render_target_formats)
        scene=s[i].count==5||s[i].count==6;
    (void)scene;
    for(unsigned i=0;i<count;++i){
        using Kind=api::pipeline_subobject_type;
        const auto& p=s[i];
        if(!p.data||p.count!=1||(p.type!=Kind::pixel_shader&&p.type!=Kind::vertex_shader&&p.type!=Kind::compute_shader))continue;
        const auto& desc=*static_cast<const api::shader_desc*>(p.data);
        const auto* code=static_cast<const char*>(desc.code);
        if(!code||desc.code_size<32||desc.code_size>16*1024*1024||std::memcmp(code,"DXBC",4))continue;
        auto word=[&](size_t off){unsigned x;std::memcpy(&x,code+off,sizeof(x));return x;};
        const auto n=word(28),bytes=word(24);
        if(n>128||bytes>desc.code_size||bytes<32+4*n)continue;
        ++shaders;
        bool names=false;
        for(unsigned j=0;j<n;++j){
            const auto o=word(32+j*4);
            if(o>bytes-8||word(o+4)>bytes-o-8)continue;
            if(!std::memcmp(code+o,"DXIL",4))++dxil;
            if(!std::memcmp(code+o,"RDEF",4)){++rdef;names=true;}
            if(!std::memcmp(code+o,"STAT",4)){++stats;names=true;}
        }
        // Literal name counts alone are not reflection. DXIL metadata can
        // be bit-packed, so only missing reflection chunks rule out layouts.
        if(names){
            std::string_view blob(code,bytes);
            const auto jitter=blob.find("TemporalAAJitter")!=std::string_view::npos;
            const auto matrix=blob.find("ClipToPrevClip")!=std::string_view::npos;
            if(jitter)++hasJitter;
            if(matrix)++hasMatrix;
#ifdef RCVR_AUDIT_DXC
            if(scene||jitter||matrix)sample(desc,p.type,id(d),signature.handle,pipe.handle);
#endif
        }
    }
}
void WINAPI before(Cmd* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade,UINT n,const D3D12_RESOURCE_BARRIER* b){
    if(!armed||!c||id(c->get_device())!=dev)return;
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    pack::Request z{},mv{},post{};
    {
#endif
    Lock lock;
    if(!armed)return;
    auto* t=devices.find(dev);
    if(!t||t->chain!=chain||!b||n>2048||t->frame!=frame.at){filter.invalidate();return;}
    color::barriers(t->db,id(c),n,b);
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    pack::onTarget(c,t->db,n,b,post);
#endif
    for(UINT i=0;i<n;++i){
        if(b[i].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        const auto& tr=b[i].Transition;
        if(!tr.pResource||(tr.Subresource!=0&&tr.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))continue;
        if(tr.StateBefore!=D3D12_RESOURCE_STATE_RENDER_TARGET&&tr.StateBefore!=D3D12_RESOURCE_STATE_DEPTH_WRITE)continue;
        auto* surface=t->db.surfaces.slot(id(tr.pResource));
        if(!surface||surface->w!=hint.atlasWidth||surface->h!=hint.atlasHeight)continue;
        auto* l=lists.slot(id(c),true);
        if(!l){filter.invalidate();continue;}
        if(!l->key){l->key=id(c);l->epoch=++serial;}
        bool safe=b[i].Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE;
        for(UINT j=0;j<i&&safe;++j){
            if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING){
                const auto& a=b[j].Aliasing;
                if(!a.pResourceBefore||!a.pResourceAfter||a.pResourceBefore==tr.pResource||a.pResourceAfter==tr.pResource)safe=false;
            }else if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION){
                const auto& m=b[j].Transition;
                if(m.pResource==tr.pResource&&(!m.Subresource||m.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))safe=false;
            }
        }
        auto ticket=filter.observe(frame,l->epoch,*surface,unsigned(tr.StateBefore),unsigned(tr.StateAfter),safe);
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
        if(safe)pack::onPlane(c,ticket,tr,z,mv);
#endif
    }
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    }
    z.submit(c,raw,facade);mv.submit(c,raw,facade);post.submit(c,raw,facade);
#endif
}
void submitted(Q* q,Cmd* c){
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
#ifdef RCVR_VENDOR_LIVE
    {Lock held;pack::submitted(q,c);}
#else
    pack::submitted(q,c);
#endif
#endif
    if(!armed)return;
    Lock lock;
    if(armed)color::submitted(id(c),id(q));
    if(armed)if(auto* l=lists.slot(id(c)))filter.submitted(frame,l->epoch,id(q));
#ifdef RCVR_AUDIT_DXC
    if(armed)camera::submitted(id(c),id(q));
#endif
}
void closed(Cmd* c){
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
#ifdef RCVR_VENDOR_LIVE
    {Lock held;pack::closed(c);}
#else
    pack::closed(c);
#endif
#endif
    if(!armed)return;
    Lock lock;
    if(armed)lists.erase(id(c));
#ifdef RCVR_AUDIT_DXC
    if(armed)camera::reset(id(c));
#endif
}
void consider(const DeviceTrace& t,const Candidate& detected){
#ifdef RCVR_VENDOR_LIVE
    if(!reg||!pack::wanted||!detected||armed)return;
    pack::defer(t,detected);
#else
    if(!reg||dev||!detected||t.frame<30||detected.atlasWidth<2600||detected.atlasWidth>4608||detected.atlasHeight>2600)return;
    dev=t.key;chain=t.chain;hint=detected;remaining=12;
    // Local logical recording ordinals. Not host generation, pose or SDK motion evidence.
    frame={t.deviceSerial,t.chainSerial,1,1,t.frame};
    armed=filter.begin(frame,hint)==pp::Result::ok;
    if(armed)color::begin();
#endif
}
void finish(const DeviceTrace& t){
    if(!armed||dev!=t.key)return;
    pp::Selection out{};
    auto result=filter.finish(t,out);
    auto report=color::finish(t,out);
#ifdef RCVR_VENDOR_LIVE
    auto& a=camera::audit;
    md::CameraPair pair{};
    bool good=result==pp::Result::ok&&a.worldMask==3&&
        md::capturePair(out,frame,a.eyes,a.submitted,a.mask,a.multiple!=0,pair);
    if(pack::src && (pack::src->probes<=4 || pack::src->probes==180)){
        color::monitor.report(report,[](const char* line){log::message(log::level::info,line);});
        const auto i=pack::slot();
        if(i>=0){
            const auto& l=pack::src->lanes[i];const auto& a=pack::batch[i];
            char msg[196];
            std::snprintf(msg,sizeof(msg),"RCVR_FG copies seq=%llu color=%u planes=%u predicted=%u ambiguous=%u",
                frame.source,unsigned(l.sentC),unsigned(l.sentZ),a.predicted.index,unsigned(a.ambiguous));
            log::message(log::level::info,msg);
        }
        char line[256];std::snprintf(line,sizeof(line),"RCVR_FG trace seq=%llu pass=%u mask=%u world=%u multiple=%u submitted=%u",
            frame.source,unsigned(result),unsigned(a.mask),unsigned(a.worldMask),unsigned(a.multiple),
            unsigned(!!a.submitted[0])+2u*unsigned(!!a.submitted[1]));
        log::message(log::level::info,line);
    }
    pack::verify(out,report,good?&pair:nullptr,a.world);
    a={};armed=false;
#else
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    pack::verify(out,report);
#endif
#ifdef RCVR_AUDIT_DXC
    camera::finish(out);
#endif
    char seq[512]{};filter.timeline(seq,sizeof(seq));log::message(log::level::info,seq);
    char line[320]{};
    std::snprintf(line,sizeof(line),"RCVR_BIND f=%u status=%u depth=%llu mv=%llu rgb=%llu shaders=%u dxil=%u rdef=%u stat=%u jitter=%u matrix=%u",
        frame.at,unsigned(result),out.z.serial,out.mv.serial,out.rgb.serial,
        shaders.load(),dxil.load(),rdef.load(),stats.load(),hasJitter.load(),hasMatrix.load());
    log::message(log::level::info,line);
    if(!--remaining||chain!=t.chain){armed=false;return;}
    if(result==pp::Result::ok)hint=out.scene;
    ++frame.source;frame.at=t.frame;
    armed=filter.begin(frame,hint)==pp::Result::ok;
    if(armed)color::begin();
#endif
}
void enable(HMODULE runtime){
    auto fn=reinterpret_cast<Reg>(GetProcAddress(runtime,"RCVRRegisterLegacy38b"));
    if(fn&&fn(before,TRUE))reg=fn;
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    if(reg)pack::enable(runtime);
#endif
#ifdef RCVR_AUDIT_DXC
    camera::events(true);
#endif
    reshade::register_event<reshade::addon_event::init_pipeline>(pipeline);
}
void disable(){
    armed=false;if(reg)reg(before,FALSE);
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
    pack::disable();
#endif
#ifdef RCVR_AUDIT_DXC
    camera::events(false);
#endif
    reshade::unregister_event<reshade::addon_event::init_pipeline>(pipeline);
}
void bound(Registry&,Id){}
void pump(){
#ifdef RCVR_RAW_DIRECTORY
    pack::pump();
#endif
}
}
