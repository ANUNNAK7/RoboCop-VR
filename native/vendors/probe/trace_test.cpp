#include "trace.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
using namespace rcvr::trace;
static Registry r;
static void capture(Id list,Id q,int side,unsigned w=1408,unsigned h=1584,Id v=102){
    Id colors[2]={101,v};
    r.bind(list,2,colors,103);
    r.viewport(list,float(side*w),0,float(w),float(h));
    r.draw(list);
    r.draw(list);
    r.submit(q,list);
}
static unsigned pairs(Id q,Registry& reg=r){
    auto* entry=reg.queues.slot(q);
    unsigned count=0;
    if(entry)for(unsigned i=0;i<entry->hits.count;++i)
        if(entry->hits.data[i].mask==3)++count;
    return count;
}
static void evidenceTests(){
    r.clearDevice();
    r.surface(1,2816,1584,10);
    r.surface(2,2816,1584,35);
    r.surface(3,2816,1584,20);
    r.view(101,1,0,false,true,true);
    r.view(102,2,35,false);
    r.view(103,3,0,true,true,true,true);
    capture(1,1,0);capture(2,1,1);
    assert(pairs(1)==3&&r.stats.defaults==4);
    auto& h=r.queues.slot(1)->hits;
    assert(h.data[0].s.format==10&&h.data[0].flags==(defaultRT|defaultDS|readOnlyHint));
    assert(h.data[1].inferred()&&h.data[1].flags==(defaultDS|readOnlyHint));
    assert(h.data[2].s.format==20&&h.data[2].flags==(defaultDS|readOnlyHint));
    r.boundary();
    capture(1,1,0);
    r.view(103,3,20,true);
    capture(2,1,1);
    assert(!pairs(1)); // Same DSV generation, different evidence.
    r.boundary();
    r.view(101,1,10,false);
    r.view(103,0,0,true,true,true);
    capture(1,1,0);capture(2,1,1);
    assert(pairs(1)==2&&r.stats.unknown==2);
    assert(r.queues.slot(1)->hits.data[0].flags==unresolvedDS);
    r.boundary();
    const Id color=102;
    r.bind(1,1,&color,0);r.viewport(1,0,0,1408,1584);r.draw(1);r.submit(1,1);
    r.bind(2,1,&color,103);r.viewport(2,1408,0,1408,1584);r.draw(2);r.submit(1,2);
    assert(!pairs(1)); // A missing DSV and an unknown DSV differ.
    r.surfaces.erase(2);
    assert(!r.resolve(102,false).key&&r.stats.stale==1&&!r.views.slot(102));
    r.view(101,0,0,false,true,true);
    assert(!r.resolve(101,false).key);
    r.clearDevice();
    // A long session can leave thousands of stale D3D12 views behind.
    for(unsigned i=0;i<8192;++i)r.views.items[i]={i+200,Surface{2,1,2816,1584,35},false};
    r.surface(1,2816,1584,35);
    r.view(101,1,35,false);
    assert(r.resolve(101,false).key==1&&!r.stats.overflows);
    r.clearDevice();
}
static Devices<2> devices;
static void deviceTests(){
    auto* a=devices.add(1);
    auto* b=devices.add(2);
    assert(a&&b&&a!=b&&!devices.add(3)&&devices.add(1)==a);
    assert(!devices.sampling()&&!devices.find(0));
    a->select(9,2048);b->select(9,2048);
    assert(devices.sampling());
    const Id color=100;
    auto submitView=[&](DeviceTrace* t,unsigned side){
        auto& db=t->db;
        db.bind(4,1,&color,0);db.viewport(4,float(side*1408),0,1408,1584);
        db.draw(4);db.submit(7,4);
    };
    for(auto& t:devices.rows){
        t.db.surface(3,2816,1584,35);
        t.db.view(100,3,35,false);
    }
    submitView(a,0);submitView(b,1);
    assert(!pairs(7,a->db)&&!pairs(7,b->db));
    a->select(10,1024);a->retire(10);
    assert(!a->accept(10,8)&&a->chain==9&&a->db.stats.foreign==1);
    submitView(a,1);
    assert(a->accept(9,7)&&pairs(7,a->db)==1&&!pairs(7,b->db));
    assert(!a->accept(10,7)&&!pairs(7,a->db));
    submitView(a,0);
    a->select(10,4096);submitView(a,1);
    assert(!pairs(7,a->db)&&a->chain==10&&a->chainSerial==2);
    const Id device=a->deviceSerial;
    devices.remove(1);
    assert(!devices.find(1)&&devices.sampling());
    submitView(b,0);
    assert(pairs(7,b->db)==1);
    auto* c=devices.add(1);
    assert(c&&c->deviceSerial!=device&&!c->active&&!c->db.resolve(100,false).key);
    b->retire(9);
    assert(!devices.sampling()&&!pairs(7,b->db));
}
int main(){
    r.surface(1,2816,1584,9);r.view(101,1,10,false);
    r.surface(2,2816,1584,33);r.view(102,2,35,false);
    r.surface(3,2816,1584,19);r.view(103,3,20,true);
    assert(r.resolve(101,false).format==10&&r.resolve(102,false).format==35);
    assert(!r.resolve(103,false).key);
    capture(1,1,0);capture(2,1,1);
    assert(pairs(1)==3&&r.stats.draws==2);
    r.boundary();
    capture(1,1,0);capture(1,2,1);
    assert(!pairs(1)&&!pairs(2));
    r.boundary();
    capture(1,1,1);
    assert(!pairs(1));
    r.boundary();
    capture(1,1,0);
    r.surface(2,2816,1584,33);
    assert(!r.resolve(102,false).key);
    r.view(102,2,35,false);
    capture(2,1,1);
    assert(pairs(1)==2);
    r.boundary();
    r.view(102,0,0,false);
    assert(!r.resolve(102,false).key);
    r.view(102,2,35,false);
    r.view(102,2,35,false,false);
    assert(!r.resolve(102,false).key);
    r.view(102,2,35,false);
    capture(1,1,0);
    r.surface(3,2816,1584,19);
    r.view(103,3,20,true);
    capture(2,1,1);
    assert(!pairs(1));
    r.boundary();
    Id v=102;
    r.viewport(4,0,0,1408,1584);
    r.bind(4,1,&v,103);
    r.draw(4);r.lists.erase(4);r.submit(1,4);
    assert(!r.queues.slot(1));
    capture(1,1,0,2816);capture(2,1,1,2816);
    assert(!pairs(1)&&!r.stats.right);
    r.boundary();
    capture(1,1,0,1400);capture(2,1,1,1408);
    assert(!pairs(1));
    r.boundary();
    r.viewport(5,0,0,1408,1584);r.bind(5,1,&v,103);
    r.draw(5);r.viewport(5,1408,0,1408,1584);r.draw(5);r.submit(2,5);
    assert(pairs(2)==2);
    r.boundary();
    r.surface(9,2832,1584,33);r.view(109,9,35,false);v=109;
    r.viewport(6,0,0,1408,1584);r.bind(6,1,&v,0);r.draw(6);
    r.viewport(6,1424,0,1408,1584);r.draw(6);r.submit(3,6);
    assert(pairs(3)==1&&r.queues.slot(3)->hits.data[0].rightX==1424);
    r.boundary();
    r.viewport(6,0,0,1408,1584);r.bind(6,1,&v,0);r.draw(6);
    r.viewport(6,1425,0,1408,1584);r.draw(6);r.submit(3,6);
    assert(!pairs(3));
    evidenceTests();deviceTests();
    std::puts("ViewTrace CPU tests OK: lists, frames, queues, generations, DSV, view bounds, default and null descriptors, stale slots, devices, auxiliary chains");
}
