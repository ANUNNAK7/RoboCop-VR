// Included inside shot after Recording, lists, and serial. All methods run
// under the existing metadata gate. Do not retain native resource handles.
namespace color {
namespace fc=rcvr::fg::metadata::final_color;
fc::Monitor monitor{};
bool tracking(Registry& db){
    if(!armed)return false;
    const auto* t=devices.find(dev);
    if(!t||&t->db!=&db)return false;
    if(t->chain!=chain||t->frame!=frame.at||t->deviceSerial!=frame.device||t->chainSerial!=frame.chain){
        monitor.invalidate();return false;
    }
    return true;
}
Id epoch(Id list){
    auto* l=lists.slot(list,true);
    if(!l){monitor.invalidate();return 0;}
    if(!l->key){l->key=list;l->epoch=++serial;}
    return l->epoch;
}
void begin(unsigned width=4224,unsigned height=2376){
    monitor.begin(frame,hint,width,height);
}
void barriers(Registry& db,Id list,UINT count,const D3D12_RESOURCE_BARRIER* b){
    if(!tracking(db))return;
    if(!b||count>2048){monitor.invalidate();return;}
    for(UINT i=0;i<count;++i){
        if(b[i].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        const auto& tr=b[i].Transition;
        if(!tr.pResource||(tr.Subresource!=0&&tr.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))continue;
        auto* s=db.surfaces.slot(id(tr.pResource));
        if(!s||!monitor.interested(*s,unsigned(tr.StateBefore),unsigned(tr.StateAfter)))continue;
        bool safe=b[i].Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE;
        for(UINT j=0;j<i&&safe;++j){
            if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING){
                const auto& a=b[j].Aliasing;
                safe=a.pResourceBefore&&a.pResourceAfter&&a.pResourceBefore!=tr.pResource&&a.pResourceAfter!=tr.pResource;
            }else if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION){
                const auto& m=b[j].Transition;
                if(m.pResource==tr.pResource&&(!m.Subresource||m.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))safe=false;
            }
        }
        monitor.transition(frame,epoch(list),*s,unsigned(tr.StateBefore),unsigned(tr.StateAfter),safe);
    }
}
fc::Prediction draw(Registry& db,Id list,unsigned n,unsigned instances){
    if(!tracking(db))return {};
    auto* l=db.lists.slot(list);
    if(!l||l->n!=1||!monitor.display(l->rt[0]))return {};
    const auto& rt=l->rt[0];
    auto* source=db.surfaces.slot(rt.key);
    if(!source||source->generation!=rt.generation){monitor.invalidate();return {};}
    return monitor.draw(frame,epoch(list),rt,l->x,l->w,l->h,n,instances,!l->hasDsv);
}
void copy(Registry& db,Id list,Id from,Id to,bool whole){
    if(!tracking(db))return;
    auto* src=db.surfaces.slot(from);
    auto* dst=db.surfaces.slot(to);
    if((src&&monitor.display(*src))||(dst&&monitor.display(*dst)))
        monitor.copy(frame,epoch(list),src,dst,whole);
}
void submitted(Id list,Id queueKey){
    if(auto* l=lists.slot(list))monitor.submitted(frame,l->epoch,queueKey);
}
fc::Report finish(const DeviceTrace& t,const pp::Selection& scene){
    auto r=monitor.finish(t,scene);
#ifndef RCVR_VENDOR_LIVE
    monitor.report(r,[](const char* line){log::message(log::level::info,line);});
#endif
    return r;
}
}
