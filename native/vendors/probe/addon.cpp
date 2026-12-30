// Stock build is metadata only. RCVR_LEGACY_QA additionally needs the matching source extension.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <reshade.hpp>
#include <cstdio>
#include <cstring>
#include <atomic>
#include "candidate.hpp"
#include "flow.hpp"
#ifdef RCVR_LEGACY_QA
#include "../readout/readout.hpp"
#include <cwchar>
#include "shot_directory.hpp"
#ifdef RCVR_VENDOR_LIVE
#undef small
#include "../../host/common.hpp"
#include "../../host/vendor_wire.hpp"
#include "../readout/color.hpp"
#endif
#ifdef RCVR_PASS_AUDIT
#include "../metadata/passes.hpp"
#include "../metadata/final_color.hpp"
#ifdef RCVR_AUDIT_DXC
#include "../metadata/dxil.hpp"
#include "../metadata/camera_pair.hpp"
#endif
#include <string_view>
#endif
#endif

namespace {
using namespace reshade;
using namespace rcvr::trace;
using Cmd=api::command_list;
using Q=api::command_queue;
using Dev=api::device;
using Usage=api::resource_usage;
Devices<3> devices;
Flows streams[3];
Flows& flows(DeviceTrace& t){return streams[&t-devices.rows];}
SRWLOCK gate=SRWLOCK_INIT;
struct Lock {
    Lock(){AcquireSRWLockExclusive(&gate);}
    ~Lock(){ReleaseSRWLockExclusive(&gate);}
};
// Fast reject only. Recheck the per-device sampling window under gate.
std::atomic<bool> active{false};
Id id(const void* p){return reinterpret_cast<uintptr_t>(p);}
#ifdef RCVR_LEGACY_QA
#ifdef RCVR_PASS_AUDIT
#include "inspect.inl"
#else
#include "shot.inl"
#endif
#endif
void start(Dev* d){
    if(d->get_api()!=api::device_api::d3d12)return;
    #ifdef RCVR_AUDIT_DXC
    shot::startReflection();
    #endif
    {Lock lock;if(devices.add(id(d)))return;}
    log::message(log::level::warning,"RCVR_TRACE D3D12 device limit reached; skipping extra device");
}
void init(Dev* dev,const api::resource_desc& d,const api::subresource_data*,Usage,api::resource r){
    const bool ok=d.type==api::resource_type::texture_2d&&d.texture.samples==1&&
        d.texture.depth_or_layers==1&&(d.usage&(Usage::render_target|Usage::depth_stencil))!=Usage::undefined;
    Lock lock;
    if(auto* t=devices.find(id(dev))){
#ifdef RCVR_AUDIT_DXC
        shot::camera::buffer(dev,r,d);
#endif
        if(ok)t->db.surface(r.handle,d.texture.width,d.texture.height,unsigned(d.texture.format));
        else t->db.surfaces.erase(r.handle);
    }
}
void freeResource(Dev* dev,api::resource r){
    Lock lock;
#ifdef RCVR_AUDIT_DXC
    shot::camera::uploads.erase(r.handle);
#endif
    if(auto* t=devices.find(id(dev)))t->db.surfaces.erase(r.handle);
}
void view(Dev* dev,api::resource r,Usage u,const api::resource_view_desc& d,api::resource_view v){
    const bool depth=(u&Usage::depth_stencil)!=Usage::undefined;
    // ReShade 6.9.1 emits unknown/unknown for Create{RTV,DSV}(resource,
    // nullptr, ...). Only infer the default for an already-known single-layer,
    // single-sample 2D resource. A null resource ALWAYS invalidates the slot.
    const bool inferred=d.type==api::resource_view_type::unknown&&d.format==api::format::unknown;
    const bool base=(d.type==api::resource_view_type::texture_2d||
        d.type==api::resource_view_type::texture_2d_array)&&d.texture.first_level==0&&d.texture.first_layer==0;
    const bool candidate=(depth||u==Usage::render_target)&&(inferred||base);
    Lock lock;
    if(auto* t=devices.find(id(dev)))
        t->db.view(v.handle,r.handle,unsigned(d.format),depth,candidate,inferred,u==Usage::depth_stencil_read);
}
void unview(Dev* dev,api::resource_view v){
    Lock lock;
    if(auto* t=devices.find(id(dev)))t->db.views.erase(v.handle);
}
template<class Fn> void record(Cmd* c,Fn fn){
    if(!active.load(std::memory_order_relaxed))return;
    const auto dev=id(c->get_device());
    Lock lock;
    if(auto* t=devices.find(dev);t&&t->active)fn(t->db);
}
void vp(Cmd* c,uint32_t first,uint32_t n,const api::viewport* v){
    record(c,[&](Registry& db){
        if(first==0&&n==1&&v)db.viewport(id(c),v->x,v->y,v->width,v->height);
        else{
            if(n>1)++db.stats.multiVP;
            db.viewport(id(c),0,0,0,0);
        }
    });
}
void bind(Cmd* c,uint32_t n,const api::resource_view* rt,api::resource_view ds){
    if(!active)return;
    Id handles[8]{};
    if(rt&&n<=8)for(unsigned i=0;i<n;++i)handles[i]=rt[i].handle;
    record(c,[&](Registry& db){db.bind(id(c),n,handles,ds.handle);
#ifdef RCVR_LEGACY_QA
        shot::bound(db,id(c));
#endif
    });
}
bool pass(Cmd* c,uint32_t n,const api::render_pass_render_target_desc* rt,
          const api::render_pass_depth_stencil_desc* ds,api::render_pass_flags){
    if(!active)return false;
    Id handles[8]{};
    if(rt&&n<=8)for(unsigned i=0;i<n;++i)handles[i]=rt[i].view.handle;
    record(c,[&](Registry& db){db.bind(id(c),n,handles,ds?ds->view.handle:0);
#ifdef RCVR_LEGACY_QA
        shot::bound(db,id(c));
#endif
    });
    return false;
}
bool end(Cmd* c){
    record(c,[&](Registry& db){db.bind(id(c),0,nullptr,0);});
    return false;
}
bool draw(Cmd* c,uint32_t n,uint32_t instances,uint32_t,uint32_t){
    if(n&&instances)record(c,[&](Registry& db){
#ifdef RCVR_AUDIT_DXC
        shot::camera::draw(db,id(c));
#endif
#ifdef RCVR_PASS_AUDIT
        auto prediction=shot::color::draw(db,id(c),n,instances);
#if defined(RCVR_RAW_DIRECTORY) || defined(RCVR_VENDOR_LIVE)
        shot::pack::predict(c,prediction);
#endif
#endif
        db.draw(id(c));
    });
    return false;
}
bool indexed(Cmd* c,uint32_t n,uint32_t instances,uint32_t,int32_t,uint32_t){
    return draw(c,n,instances,0,0);
}
bool mesh(Cmd* c,uint32_t x,uint32_t y,uint32_t z){
    if(x&&y&&z)record(c,[&](Registry& db){++db.stats.mesh;db.draw(id(c));});
    return false;
}
bool indirect(Cmd* c,api::indirect_command type,api::resource,uint64_t,uint32_t,uint32_t){
    // D3D12 ExecuteIndirect sends "unknown" and MaxCommandCount. It can
    // dispatch compute work or execute zero draws, even with live RTVs.
    record(c,[&](Registry& db){
        ++db.stats.indirect;
        if(type==api::indirect_command::unknown)++db.stats.unknownIndirect;
    });
    return false;
}
template<class F> void change(Cmd* c,F fn){
    if(!active.load(std::memory_order_relaxed))return;
    const auto dev=id(c->get_device());
    Lock lock;
    if(auto* t=devices.find(dev);t&&t->active)fn(t->db,flows(*t));
}
void barrier(Cmd* c,uint32_t count,const api::resource* r,const Usage* from,const Usage* to){
    if(!r||!from||!to)return;
    change(c,[&](Registry& db,Flows& s){
        for(unsigned i=0;i<count;++i)
            s.record(id(c),db.surfaces.slot(r[i].handle),Op::transition,unsigned(from[i]),unsigned(to[i]));
    });
}
bool copyResource(Cmd* c,api::resource src,api::resource dst){
    change(c,[&](Registry& db,Flows& s){
#ifdef RCVR_PASS_AUDIT
        shot::color::copy(db,id(c),src.handle,dst.handle,true);
#endif
        s.record(id(c),db.surfaces.slot(src.handle),Op::copy);
        s.record(id(c),db.surfaces.slot(dst.handle),Op::wholeDest);
    });
    return false;
}
bool copyRegion(Cmd* c,api::resource src,uint32_t sub,const api::subresource_box* box,api::resource dst,uint32_t ds,
                const api::subresource_box*,api::filter_mode){
    change(c,[&](Registry& db,Flows& s){
#ifdef RCVR_PASS_AUDIT
        shot::color::copy(db,id(c),src.handle,dst.handle,sub==0&&ds==0&&!box);
#endif
        const auto* surf=db.surfaces.slot(src.handle);
        if(surf){
            const bool whole=!box||(!box->left&&!box->top&&!box->front&&box->right==surf->w&&box->bottom==surf->h&&box->back==1);
            s.record(id(c),surf,whole?Op::region:Op::partial,0,0,sub);
        }
        s.record(id(c),db.surfaces.slot(dst.handle),Op::regionDest,0,0,ds);
    });
    return false;
}
bool clearColor(Cmd* c,api::resource_view rt,const float*,uint32_t,const api::rect*){
    change(c,[&](Registry& db,Flows& s){
        if(auto* v=db.views.slot(rt.handle))s.record(id(c),&v->surface,Op::clear);
    });
    return false;
}
bool clearDepth(Cmd* c,api::resource_view rt,const float*,const uint8_t*,uint32_t,const api::rect*){
    return clearColor(c,rt,nullptr,0,nullptr);
}
void reset(Cmd* c){
#ifdef RCVR_LEGACY_QA
    shot::closed(c);
#endif
    change(c,[&](Registry& db,Flows& s){db.lists.erase(id(c));s.lists.erase(id(c));});}
void submit(Q* q,Cmd* c){
#ifdef RCVR_LEGACY_QA
    shot::submitted(q,c);
#endif
    if(!active||q->get_device()!=c->get_device())return;
    change(c,[&](Registry& db,Flows& s){db.submit(id(q),id(c));s.finish(id(q),id(c));});
}
void freeQueue(Q* q){
    const auto dev=id(q->get_device());
    Lock lock;
    if(auto* t=devices.find(dev)){t->db.queues.erase(id(q));flows(*t).queues.erase(id(q));}
}
void present(Q* queue,api::swapchain* chain,const api::rect*,const api::rect*,uint32_t,const api::rect*){
    if(!queue||!chain||queue->get_device()!=chain->get_device())return;
#ifdef RCVR_LEGACY_QA
#ifdef RCVR_VENDOR_LIVE
    shot::pack::pump(queue);
#else
    shot::pump();
#endif
#endif
    const auto dev=id(queue->get_device());
    Stats stats;
    Flow flow,other;
    Candidate candidate;
    Hits<192> report;
    unsigned f,stereo=0,seen=0,inferred=0,source=0,queueCount=0;
    Id deviceSerial,chainSerial;
    bool logFrame=false;
    {
        Lock lock;
        auto* t=devices.find(dev);
        if(!t)return;
        if(!t->chain)t->select(id(chain),0);
        if(!t->accept(id(chain),id(queue)))return;
        deviceSerial=t->deviceSerial;chainSerial=t->chainSerial;
        Registry& db=t->db;
        f=++t->frame;
#ifdef RCVR_PASS_AUDIT
        shot::finish(*t);
#endif
        if(t->active){
            stats=db.stats;
            auto* q=db.queues.slot(id(queue));
            for(auto& row:db.queues.items)if(row.key){
                ++queueCount;
                if(!q||row.hits.count>q->hits.count)q=&row;
            }
            if(q)source=q->key==id(queue)?1:2;
            if(q){
                for(unsigned j=0;j<q->hits.count;++j)if(q->hits.data[j].mask==3){
                    ++stereo;
                    if(q->hits.data[j].inferred())++inferred;
                }
                if(stereo)++t->pairs;
            }
            seen=t->pairs;
            logFrame=(stereo&&(seen<=3||seen%18==0))||f<=3||f%120==0||f%120==1;
#ifdef RCVR_VENDOR_LIVE
            if(shot::pack::wanted&&!shot::armed)shot::consider(*t,uniqueQueue(db));
            logFrame=false;
#endif
            if(logFrame){
                candidate=uniqueQueue(db);
#ifdef RCVR_LEGACY_QA
                shot::consider(*t,candidate);
#endif
                for(auto& row:flows(*t).queues.items)if(row.key)
                    (q&&row.key==q->key?flow:other).merge(row.flow);
                flow.over+=flows(*t).over;
                if(q)report=q->hits;
                else report=db.observed;
            }
        }
        db.boundary();flows(*t).boundary();
        t->active=f<60||f%120<8;
#ifdef RCVR_VENDOR_LIVE
        t->active=shot::pack::wanted;
#endif
        active=devices.sampling();
    }
    if(!logFrame)return;
    char line[512];
    std::snprintf(line,sizeof(line),"RCVR_TRACE frame=%u pairs=%u seen=%u binds=%u unknown=%u draws=%u submits=%u L=%u R=%u overflow=%u"
        " dev=%llu chain=%llu explicit=%u inferred=%u defaultBinds=%u stale=%u indirect=%u unknownIndirect=%u mesh=%u multiVP=%u foreign=%u",
        f,stereo,seen,stats.binds,stats.unknown,stats.draws,stats.submits,stats.left,stats.right,stats.overflows,
        deviceSerial,chainSerial,stereo-inferred,inferred,stats.defaults,stats.stale,stats.indirect,stats.unknownIndirect,
        stats.mesh,stats.multiVP,stats.foreign);
    log::message(log::level::info,line);
    if(candidate){
        std::snprintf(line,sizeof(line),"RCVR_CANDIDATE dev=%llu chain=%llu f=%u depth=%llu motion=%llu color=%llu view=%ux%u tex=%ux%u rightX=%u layout=%u verified=0",
            deviceSerial,chainSerial,f,candidate.depth,candidate.motion,candidate.color,
            candidate.width,candidate.height,candidate.atlasWidth,candidate.atlasHeight,candidate.x,unsigned(candidate.layout));
        log::message(log::level::info,line);
    }
    if(candidate){
        for(const auto* actions:{&flow,&other}){
            for(unsigned i=0;i<actions->length;++i){
                auto& row=actions->entries[i];
                auto type=row.generation==candidate.motion?"mv":row.generation==candidate.depth?"z":row.generation==candidate.color?"rgb":nullptr;
                if(!type)continue;
                std::snprintf(line,sizeof(line),"RCVR_FLOW f=%u type=%s id=%llu scene=%u op=%u from=%x to=%x sub=%u count=%u overflow=%u",
                    f,type,row.generation,unsigned(actions==&flow),unsigned(row.op),row.before,row.after,row.sub,row.n,actions->over);
                log::message(log::level::info,line);
            }
        }
    }
    if(f<4||f%120==1){
        std::snprintf(line,sizeof(line),"RCVR_VP f=%u chain=%llu origin=%u queues=%u hits=%u ",f,chainSerial,source,queueCount,report.count);
        for(unsigned j=0;j<stats.samples;++j){
            auto& v=stats.vp[j];
            auto n=std::strlen(line);
            if(n+55>=sizeof(line))break;
            std::snprintf(line+n,sizeof(line)-n,"%u,%u:%ux%u(%u) ",v.x,v.y,v.w,v.h,v.n);
        }
        log::message(log::level::info,line);
    }
    if(f>3&&f%240!=1&&!(stereo&&seen<=3))return;
    for(unsigned i=0;i<report.count;++i){
        auto& h=report.data[i];
        if(h.mask!=3&&f>3&&stereo&&h.s.format!=11&&h.s.format!=35&&h.slot!=8)continue;
        std::snprintf(line,sizeof(line),"RCVR_PLANE f=%u mask=%u view=%ux%u tex=%ux%u fmt=%u id=%llu dsv=%llu slot=%u mrt=%u"
            " dev=%llu chain=%llu defaultRTV=%u defaultDSV=%u unknownDSV=%u dsvReadHint=%u origin=%u rightX=%u",
            f,h.mask,h.w,h.h,h.s.w,h.s.h,h.s.format,h.s.generation,h.depth,h.slot,h.mrt,
            deviceSerial,chainSerial,unsigned(!!(h.flags&defaultRT)),unsigned(!!(h.flags&defaultDS)),
            unsigned(!!(h.flags&unresolvedDS)),unsigned(!!(h.flags&readOnlyHint)),source,h.rightX);
        log::message(log::level::info,line);
    }
}
void startChain(api::swapchain* chain,bool){
    const auto dev=id(chain->get_device());
    if(chain->get_device()->get_api()!=api::device_api::d3d12)return;
    // Prefer the largest game window. This only ranks swapchains and
    // never determines the dimensions or identity of an eye.
    RECT r{};
    const auto window=static_cast<HWND>(chain->get_hwnd());
    const Id pixels=window&&GetClientRect(window,&r)&&r.right>0&&r.bottom>0?
        Id(r.right)*Id(r.bottom):0;
    Lock lock;
    if(auto* t=devices.find(dev)){t->select(id(chain),pixels);flows(*t).boundary();}
    active=devices.sampling();
}
void restart(api::swapchain* chain,bool){
    const auto dev=id(chain->get_device());
    Lock lock;
    if(auto* t=devices.find(dev)){t->retire(id(chain));flows(*t).boundary();}
    active=devices.sampling();
}
void destroy(Dev* d){
    Lock lock;
    if(auto* t=devices.find(id(d)))flows(*t).boundary();
    devices.remove(id(d));
    active=devices.sampling();
}
}
#define TRACE_EVENTS(A) \
 A(barrier,barrier) A(copy_resource,copyResource) A(copy_texture_region,copyRegion) A(clear_render_target_view,clearColor) A(clear_depth_stencil_view,clearDepth) \
 A(init_device,start) A(init_swapchain,startChain) A(destroy_command_queue,freeQueue) A(dispatch_mesh,mesh) \
 A(init_resource,init) A(destroy_resource,freeResource) A(init_resource_view,view) A(destroy_resource_view,unview) \
 A(bind_viewports,vp) A(bind_render_targets_and_depth_stencil,bind) A(begin_render_pass,pass) A(end_render_pass,end) \
 A(draw,draw) A(draw_indexed,indexed) A(draw_or_dispatch_indirect,indirect) A(reset_command_list,reset) \
 A(destroy_command_list,reset) A(finish_execute_command_list,submit) A(present,present) A(destroy_swapchain,restart) A(destroy_device,destroy)
extern "C" {
#ifdef RCVR_VENDOR_LIVE
__declspec(dllexport) const char* NAME="RCVR Frame Inputs";
__declspec(dllexport) const char* DESCRIPTION="RCVR Family D3D12 pre-UI color, depth, camera and motion for both eyes";
#else
__declspec(dllexport) const char* NAME="RCVR ViewTrace";
#if defined(RCVR_RAW_DIRECTORY) && defined(RCVR_PASS_AUDIT)
__declspec(dllexport) const char* DESCRIPTION="QA camera and three stereo samples of color before/after UI, depth and motion";
#elif defined(RCVR_PASS_AUDIT)
__declspec(dllexport) const char* DESCRIPTION="Stereo queue and reflection metadata only";
#elif defined(RCVR_LEGACY_QA)
__declspec(dllexport) const char* DESCRIPTION="QA stereo draw metadata and two native plane samples";
#else
__declspec(dllexport) const char* DESCRIPTION="Diagnostic stereo draw metadata only";
#endif
#endif
__declspec(dllexport) bool AddonInit(HMODULE addon,HMODULE runtime){
    if(!reshade::register_addon(addon,runtime))return false;
#ifdef RCVR_LEGACY_QA
    shot::enable(runtime);
#endif
#define REG(e,f) reshade::register_event<reshade::addon_event::e>(f);
    TRACE_EVENTS(REG)
#undef REG
    return true;
}
__declspec(dllexport) void AddonUninit(HMODULE addon,HMODULE runtime){
#ifdef RCVR_LEGACY_QA
    shot::disable();
#endif
#define UNREG(e,f) reshade::unregister_event<reshade::addon_event::e>(f);
    TRACE_EVENTS(UNREG)
#undef UNREG
    reshade::unregister_addon(addon,runtime);
}
}
