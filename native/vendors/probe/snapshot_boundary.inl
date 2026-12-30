void onTarget(Cmd* c,Registry& db,UINT n,const D3D12_RESOURCE_BARRIER* b,Request& postReq){
    int i=slot();if(!indexReg)return;
    for(UINT k=0;k<n;++k){
        if(b[k].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        const auto& tr=b[k].Transition;
        if(!tr.pResource||(tr.Subresource&&tr.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))continue;
        auto s=db.surfaces.slot(id(tr.pResource));
        if(!s||s->w!=4224||s->h!=2376||s->format!=24)continue;
        if(!tr.StateBefore&&tr.StateAfter==4&&b[k].Flags==0)
            swap[s->generation%8]={s->generation,tr.pResource};
        if(i<0)continue;
        auto& a=batch[i];
        if(!tr.StateBefore&&tr.StateAfter==4&&b[k].Flags==0){
            if(a.token&&a.token!=s->generation)a.ambiguous=true;
            a.token=s->generation;a.target=tr.pResource;
        }
        if(tr.StateBefore==4&&!tr.StateAfter&&b[k].Flags==0){
            bool safe=true;
            for(UINT j=0;j<k;++j)if(b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING||
                (b[j].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&b[j].Transition.pResource==tr.pResource))safe=false;
            if(!safe||a.postGen){a.ambiguous=true;continue;}
            a.postGen=s->generation;
            postReq.stage(c,i*planes+post,s->generation,tr.pResource,DXGI_FORMAT_R10G10B10A2_UNORM,tr.StateBefore,0);
        }
    }
}
void onPlane(Cmd* c,const pp::Ticket& t,const D3D12_RESOURCE_TRANSITION_BARRIER& tr,Request& z,Request& mv){
    int i=slot();if(i<0||!indexReg||!t)return;
    auto& a=batch[i];
    if(t.serial==hint.depth&&t.from==0x10&&t.to==0x60&&++a.depths==3){
        a.z=t;z.stage(c,i*planes+depth,t.serial,tr.pResource,DXGI_FORMAT_D32_FLOAT_S8X24_UINT,tr.StateBefore,t.to);
    }
    if(t.serial==hint.motion&&t.from==4&&t.to==(hint.layout==Layout::sixTargets?0x40u:8u)&&!a.mv){
        a.mv=t;mv.stage(c,i*planes+motion,t.serial,tr.pResource,DXGI_FORMAT_R16G16B16A16_UNORM,tr.StateBefore,t.to);
    }
}
void predict(Cmd* c,const fc::Prediction& p){
    int i=slot();if(i<0||!indexReg)return;
    auto& a=batch[i];
    if(a.waitList==id(c))a.waitList=0;
    if(!p||a.predicted)return;
    a.predicted=p;a.waitList=id(c);
}
void WINAPI indexed(Cmd* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade,UINT,const D3D12_RESOURCE_BARRIER*){
    if(!armed||!c||!raw||!facade||id(c->get_device())!=dev)return;
    Request req{};
    {
        Lock lock;
        int i=slot();if(!armed||i<0)return;
        auto& a=batch[i];
        if(a.waitList!=id(c))return;
        a.waitList=0;
        auto& p=a.predicted;auto t=devices.find(dev);
        const auto previous=swap[p.resource%8];
        if(!a.target&&p.resource&&previous.generation==p.resource)a.target=previous.resource;
        if(!t||t->frame!=frame.at||t->chain!=chain||!p.frame.same(frame)||p.format!=24||
           a.ambiguous||!a.target||(a.token&&p.resource!=a.token)||color::epoch(id(c))!=p.list)return;
        auto l=t->db.lists.slot(id(c));auto s=t->db.surfaces.slot(id(a.target));
        if(!l||l->n!=1||l->hasDsv||!s||s->generation!=p.resource||l->rt[0].inferred||
           l->rt[0].generation!=p.resource||l->rt[0].key!=s->key||l->rt[0].format!=24||
           l->x||l->w!=p.width||l->h!=p.height)return;
        // The very next native indexed draw writes this single RTV. The
        // source extension guarantees no active pass or predicated draw.
        req.stage(c,i*planes+pre,p.resource,a.target,DXGI_FORMAT_R10G10B10A2_UNORM,D3D12_RESOURCE_STATE_RENDER_TARGET,4);
    }
    req.submit(c,raw,facade);
}
