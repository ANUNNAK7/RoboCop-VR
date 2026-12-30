// Event replay only. Deliberately use non-dereferenceable identities.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../eye_targets.hpp"
#include "../family_tags.hpp"
#include <cstdlib>

namespace {
using namespace rcvr::direct::eyes;
namespace d=rcvr::direct::eyes::detail;
#define CHECK(b) do{if(!(b)){std::fprintf(stderr,"FAIL eye_targets:%d\n",__LINE__);std::exit(1);}}while(false)
void familyTags(){
    using namespace rcvr::direct;
    FamilyTags tags{};
    FamilyTagCursor cursor;
    unsigned reads=0;
    auto decode=[&](unsigned slot) noexcept {
        CHECK(slot==reads%ringSize);
        ++reads;
        return reads==3?-1:int(reads);
    };
    // Neither submitting a frame nor finish_present guarantees completion.
    CHECK(!cursor.harvest(tags,0,1,decode));
    CHECK(!cursor.harvest(tags,UINT64_MAX,1,decode));
    CHECK(!cursor.harvest(tags,2,1,decode));
    CHECK(cursor.harvest(tags,1,1,decode)==1);
    CHECK(familyCode(load(tags.word[0]),1)==1);
    // Next Present can observe exactly the same fence as finish_present.
    CHECK(!cursor.harvest(tags,1,2,decode)&&reads==1);
    CHECK(cursor.harvest(tags,3,4,decode)==2);
    CHECK(familyCode(load(tags.word[1]),2)==2&&load(tags.word[2])==0);
    CHECK(!cursor.harvest(tags,2,4,decode)&&reads==3);
    CHECK(!cursor.harvest(tags,4,4+ringSize,decode)&&reads==3);
    CHECK(cursor.harvest(tags,3+ringSize,3+ringSize,decode)==ringSize);
    CHECK(familyCode(load(tags.word[0]),1)<0&&familyCode(load(tags.word[0]),ringSize+1)==ringSize+1);
    CHECK(cursor.decoded==3+ringSize&&reads==3+ringSize);
}
auto* const dev=reinterpret_cast<api::device*>(uintptr_t{1});
auto* const other=reinterpret_cast<api::device*>(uintptr_t{2});
const auto size=d::sizeKey(1824,2000);
api::resource_desc desc(unsigned w){
    return {w,2000,1,1,api::format::r11g11b10_float,1,
        api::memory_heap::default_,Usage::render_target|Usage::shader_resource};
}
void descriptors(){
    auto l=desc(1824),r=desc(1826);
    {
        d::TargetProbe probe;
        auto depth=l;depth.texture.format=api::format::r32_typeless;
        depth.usage=Usage::depth_stencil|Usage::shader_resource;
        CHECK(probe.category(depth,size)==1);
        auto motion=l;motion.texture.format=api::format::r16g16_float;
        CHECK(probe.category(motion,size)==2&&probe.category(l,size)==0);
        probe.init(1,depth,1);probe.init(2,depth,1);
        probe.observe(2,Usage::depth_stencil_write);probe.observe(2,Usage::shader_resource);
        probe.items[0].last=&motion;
        probe.closeEye(&depth,0);
        CHECK(!probe.items[0].l);
        probe.closeEye(&motion,1);probe.closeEye(&motion,0);
        CHECK(probe.items[0].r==1&&!probe.items[0].l);
        probe.items[0].last=&depth;probe.resetList(&depth);probe.closeEye(&depth,0);
        CHECK(!probe.items[0].l);
        probe.resetList(&motion);probe.resetList(&depth);
        probe.observe(2,Usage::depth_stencil_write,&motion);
        probe.closeEye(&depth,0);
        probe.submit(dev,&motion);probe.submit(other,&depth);
        CHECK(!probe.items[1].nearby[0]); // cross-queue exclusion
        probe.submit(dev,&depth);
        CHECK(probe.items[1].nearby[0]==1);
        probe.submit(dev,&motion);probe.present();probe.submit(dev,&depth);
        CHECK(probe.items[1].nearby[0]==1); // Present boundary
        probe.submit(dev,&motion);probe.resetList(&depth);probe.closeEye(&depth,1);
        probe.submit(dev,&depth);CHECK(probe.items[1].nearby[1]==1);
        probe.remove(2);probe.observe(2,Usage::depth_stencil_write);
        CHECK(probe.groups[0].live==1&&probe.groups[0].peak==2&&probe.groups[0].cycles==1&&probe.groups[0].writes==2);
    }
    CHECK(d::side(l,size)==0&&d::side(r,size)==1);
    auto x=l;x.texture.width++;CHECK(d::side(x,size)==-1);
    x=l;x.texture.height++;CHECK(d::side(x,size)==-1);
    x=l;x.texture.samples=2;CHECK(d::side(x,size)==-1);
    x=l;x.texture.depth_or_layers=2;CHECK(d::side(x,size)==-1);
    x=l;x.texture.levels=2;CHECK(d::side(x,size)==-1);
    x=l;x.texture.format=api::format::r10g10b10a2_unorm;CHECK(d::side(x,size)==-1);
    x=l;x.usage=Usage::render_target;CHECK(d::side(x,size)==-1);
    x=l;x.usage=Usage::shader_resource;CHECK(d::side(x,size)==-1);
    x=l;x.flags=api::resource_flags::shared;CHECK(d::side(x,size)==-1);
    x=l;x.heap=api::memory_heap::readback;CHECK(d::side(x,size)==-1);
    CHECK(!d::sizeKey(0,2000)&&!d::sizeKey(1824,65535));
}
void history(){
    d::Inventory db;db.arm(size);
    db.init(dev,10,0,500);db.init(dev,11,0,501);db.init(dev,12,1,502);
    db.init(other,13,1,505);db.destroy(other,11);
    db.init(dev,14,0,515);db.destroy(dev,14);
    db.request(dev,size,42,1501);
    const auto s=db.inspect();
    CHECK(s.beforeRequest==4&&s.priorSerial[0]==2&&s.priorSerial[1]==3);
    CHECK(s.unique&&s.serial[0]==2&&s.serial[1]==3&&!s.active&&!s.allowSample);
    CHECK(db.find(10)<0&&db.find(13)<0&&db.find(14)<0);
    db.request(dev,size,43,1502);CHECK(!db.inspect().unique&&!db.mask());
    db.arm(size);
    db.init(dev,20,0,2000);db.init(dev,21,1,2010);
    db.request(other,size,44,2011);CHECK(!db.inspect().unique&&!db.mask());
    db.arm(size);
    db.init(dev,20,0,3000);db.init(dev,21,1,3010);
    db.request(dev,d::sizeKey(1536,1536),45,3012);CHECK(!db.mask());
    db.arm(size);
    db.init(dev,20,0,4000);db.init(dev,21,1,4010);
    db.request(dev,size,46,5011);CHECK(!db.mask());
}
void events(){
    static_assert(!Snapshot::tagged);
    d::Inventory db;db.request(dev,size,5,0);
    db.init(dev,1,0,30);db.init(dev,2,1,35);
    const auto step=[&]{
        db.barrier(1,Usage::render_target,Usage::shader_resource_pixel);
        db.barrier(2,Usage::copy_dest,Usage::shader_resource);
        db.barrier(777,Usage::render_target,Usage::shader_resource);
        return db.inspect();
    };
    CHECK(!step().verified&&!step().verified);
    auto ok=step();
    CHECK(ok.verified&&ok.active&&ok.events[0]==1&&ok.writes[1]==1);
    CHECK(ok.state[0]==Usage::shader_resource_pixel&&ok.state[1]==Usage::shader_resource);
    CHECK(!ok.allowSample);
    db.init(dev,2,1,3100);
    CHECK(step().verified);
    db.destroy(dev,2);db.init(dev,2,1,3110);
    auto reset=step();
    CHECK(reset.streak==1&&reset.serial[1]>ok.serial[1]);
    db.init(dev,3,1,3150);
    CHECK(!step().unique&&!step().verified);
    db.destroy(dev,3);CHECK(step().unique);
    db.barrier(2,Usage::render_target,Usage::shader_resource);
    CHECK(!db.inspect().active);
    for(unsigned i=2;i<=d::capacity;++i)db.init(dev,i+10,1,3170);
    for(unsigned i=2;i<=d::capacity;++i)db.destroy(dev,i+10);
    CHECK(db.overflow&&!step().unique);
}
void replay(){
    d::armedSize=size;cancel();
    d::init(dev,desc(1824),nullptr,Usage::undefined,{1});
    d::init(dev,desc(1825),nullptr,Usage::undefined,{2});
    d::init(other,desc(1826),nullptr,Usage::undefined,{3});
    d::init(dev,desc(1826),nullptr,Usage::undefined,{4});
    CHECK(d::db.find(1)>=0&&d::db.find(2)<0&&d::db.find(3)<0&&d::db.find(4)>=0);
    d::db.request(dev,size,1,GetTickCount64());d::device.store(dev);
    const api::resource ids[]={{1},{4},{0}};
    const Usage before[]={Usage::render_target,Usage::copy_dest,Usage::undefined};
    const Usage after[]={Usage::shader_resource,Usage::shader_resource,Usage::undefined};
    d::barrier(reinterpret_cast<api::command_list*>(uintptr_t{3}),3,ids,before,after);
    CHECK(d::db.inspect().active);
    d::destroy(other,{1});CHECK(d::db.find(1)>=0);
    d::destroy(dev,{1});CHECK(d::db.find(1)<0);
    d::destroyDevice(dev);CHECK(!d::mask.load()&&!d::device.load());
    d::armedSize=0;cancel();
}
}
namespace {
// COM stand-in asserts that neither reference counting operation can call
// back into a held lock. No other COM method should ever be called.
struct MockResource final: ID3D12Resource {
    ULONG refs=1;
    ULONG STDMETHODCALLTYPE AddRef() override {
        CHECK(TryAcquireSRWLockExclusive(&d::gate));
        ReleaseSRWLockExclusive(&d::gate);
        return ++refs;
    }
    ULONG STDMETHODCALLTYPE Release() override {
        CHECK(refs>1&&TryAcquireSRWLockExclusive(&d::gate));
        ReleaseSRWLockExclusive(&d::gate);
        return --refs;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,UINT*,void*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,UINT,const void*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID,const IUnknown*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID,void**) override {std::abort();}
    HRESULT STDMETHODCALLTYPE Map(UINT,const D3D12_RANGE*,void**) override {std::abort();}
    void STDMETHODCALLTYPE Unmap(UINT,const D3D12_RANGE*) override {std::abort();}
#ifdef WIDL_EXPLICIT_AGGREGATE_RETURNS
    D3D12_RESOURCE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_RESOURCE_DESC*) override {std::abort();}
#else
    D3D12_RESOURCE_DESC STDMETHODCALLTYPE GetDesc() override {std::abort();}
#endif
    D3D12_GPU_VIRTUAL_ADDRESS STDMETHODCALLTYPE GetGPUVirtualAddress() override {std::abort();}
    HRESULT STDMETHODCALLTYPE WriteToSubresource(UINT,const D3D12_BOX*,const void*,UINT,UINT) override {std::abort();}
    HRESULT STDMETHODCALLTYPE ReadFromSubresource(void*,UINT,UINT,UINT,const D3D12_BOX*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetHeapProperties(D3D12_HEAP_PROPERTIES*,D3D12_HEAP_FLAGS*) override {std::abort();}
    api::resource id() {return {reinterpret_cast<uint64_t>(this)};}
};
struct MockQueue final: ID3D12CommandQueue {
    ULONG refs=1;
    ULONG STDMETHODCALLTYPE AddRef() override {
        CHECK(TryAcquireSRWLockExclusive(&d::gate));
        ReleaseSRWLockExclusive(&d::gate);
        return ++refs;
    }
    ULONG STDMETHODCALLTYPE Release() override {
        CHECK(refs>1&&TryAcquireSRWLockExclusive(&d::gate));
        ReleaseSRWLockExclusive(&d::gate);
        return --refs;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,UINT*,void*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,UINT,const void*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID,const IUnknown*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID,void**) override {std::abort();}
    void STDMETHODCALLTYPE UpdateTileMappings(ID3D12Resource*,UINT,const D3D12_TILED_RESOURCE_COORDINATE*,const D3D12_TILE_REGION_SIZE*,ID3D12Heap*,UINT,const D3D12_TILE_RANGE_FLAGS*,const UINT*,const UINT*,D3D12_TILE_MAPPING_FLAGS) override {std::abort();}
    void STDMETHODCALLTYPE CopyTileMappings(ID3D12Resource*,const D3D12_TILED_RESOURCE_COORDINATE*,ID3D12Resource*,const D3D12_TILED_RESOURCE_COORDINATE*,const D3D12_TILE_REGION_SIZE*,D3D12_TILE_MAPPING_FLAGS) override {std::abort();}
    void STDMETHODCALLTYPE ExecuteCommandLists(UINT,ID3D12CommandList*const*) override {std::abort();}
    void STDMETHODCALLTYPE SetMarker(UINT,const void*,UINT) override {std::abort();}
    void STDMETHODCALLTYPE BeginEvent(UINT,const void*,UINT) override {std::abort();}
    void STDMETHODCALLTYPE EndEvent() override {std::abort();}
    HRESULT STDMETHODCALLTYPE Signal(ID3D12Fence*,UINT64) override {std::abort();}
    HRESULT STDMETHODCALLTYPE Wait(ID3D12Fence*,UINT64) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetTimestampFrequency(UINT64*) override {std::abort();}
    HRESULT STDMETHODCALLTYPE GetClockCalibration(UINT64*,UINT64*) override {std::abort();}
#ifdef WIDL_EXPLICIT_AGGREGATE_RETURNS
    D3D12_COMMAND_QUEUE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_COMMAND_QUEUE_DESC*) override {std::abort();}
#else
    D3D12_COMMAND_QUEUE_DESC STDMETHODCALLTYPE GetDesc() override {std::abort();}
#endif
};
void gpu(){
    auto* q=reinterpret_cast<api::command_queue*>(uintptr_t{43});
    auto* another=reinterpret_cast<api::command_queue*>(uintptr_t{44});
    auto* cmd=reinterpret_cast<api::command_list*>(uintptr_t{45});
    MockResource l,r,spare;
    MockQueue mainQueue,writerQueue;
    d::armedSize=0;cancel();
    d::gpu.presentId=reinterpret_cast<uint64_t>(&mainQueue);
    const auto reg=[](api::device* owner,MockResource& obj,unsigned width){
        d::init(owner,desc(width),nullptr,Usage::undefined,obj.id());
    };
    reg(dev,l,1824);CHECK(l.refs==1);
    d::db.request(dev,size,7,10);d::gpu.queue=q;d::dimensions.store(size);d::device.store(dev);
    reg(dev,l,1824);reg(dev,r,1826);reg(dev,l,1824);
    reg(other,spare,1824);reg(dev,spare,1825);
    CHECK(l.refs==2&&r.refs==2&&spare.refs==1);
    const auto inspect=[](){
        d::Retired retired;
        d::Lease ready[2];
        auto out=d::db.inspect();
        d::gpu.inspect(d::db,out,retired,ready);
        if(ready[0]&&ready[1]){
            out.held[0]=*ready[0];out.held[1]=*ready[1];out.allowSample=true;
        }
        return out;
    };
    auto* left=&l;
    const auto submit=[&](api::command_queue* target,Usage last=Usage::shader_resource){
        d::resetList(cmd);
        const api::resource ids[]={left->id(),r.id(),left->id(),r.id()};
        const Usage before[]={Usage::shader_resource,Usage::shader_resource,Usage::render_target,Usage::render_target};
        const Usage after[]={Usage::render_target,Usage::render_target,Usage::shader_resource_pixel,last};
        d::barrier(cmd,4,ids,before,after);
        if(target){
            WriterPin live(target==q?&mainQueue:&writerQueue);
            d::gpu.finish(live,cmd,d::db);
        }
        return inspect();
    };
    CHECK(!submit(nullptr).allowSample&&!submit(another).allowSample);
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    CHECK(!submit(q,Usage::shader_resource_non_pixel).allowSample);
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    CHECK(!inspect().allowSample&&l.refs==2&&r.refs==2);
    CHECK(submit(q).allowSample);
    CHECK(!inspect().allowSample&&!inspect().allowSample&&submit(q).allowSample);
    for(int gap=0;gap<8;++gap)CHECK(!inspect().allowSample);
    CHECK(submit(q).allowSample);
    for(int gap=0;gap<64;++gap)CHECK(!inspect().allowSample);
    CHECK(submit(q).allowSample);
    for(int gap=0;gap<65;++gap)CHECK(!inspect().allowSample);
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    CHECK(!submit(another).allowSample&&!submit(another).allowSample);
    {
        auto split=submit(another);
        CHECK(split.allowSample&&split.writer.Get()==&writerQueue&&writerQueue.refs==2);
    }
    CHECK(mainQueue.refs==1&&writerQueue.refs==1);
    // Two different submission queues for the two eyes invalidate this frame.
    for(unsigned i=0;i<2;++i){
        auto* list=reinterpret_cast<api::command_list*>(uintptr_t{50+i});
        const auto id=i?r.id():l.id();
        const auto before=Usage::render_target,after=Usage::shader_resource;
        d::barrier(list,1,&id,&before,&after);
        WriterPin live(i?&mainQueue:&writerQueue);
        d::gpu.finish(live,list,d::db);
    }
    CHECK(!inspect().allowSample);
    CHECK(!submit(another).allowSample&&!submit(another).allowSample&&submit(another).allowSample);
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    reg(dev,spare,1824);
    CHECK(!submit(q).allowSample);
    d::destroy(dev,spare.id());CHECK(spare.refs==1);
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    auto downstream=submit(q);
    CHECK(!downstream.writer&&downstream.held[0].Get()==&l&&downstream.held[1].Get()==&r);
    CHECK(l.refs==3&&r.refs==3);
    // Pauses do not cause another init_resource when the same views resume.
    for(unsigned i=0;i<600;++i)CHECK(!inspect().allowSample);
    CHECK(l.refs==3&&r.refs==3);
    CHECK(!submit(q).allowSample&&!inspect().allowSample);
    CHECK(!submit(q).allowSample&&!inspect().allowSample);
    CHECK(submit(q).allowSample);
    // A one-sided submission, unlike a blank Present, breaks verification.
    {
        d::resetList(cmd);
        const auto id=l.id();
        const auto before=Usage::render_target,after=Usage::shader_resource;
        d::barrier(cmd,1,&id,&before,&after);
        WriterPin live(&mainQueue);
        d::gpu.finish(live,cmd,d::db);
        CHECK(!inspect().allowSample);
    }
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    // Discard both the in-flight recording and writer when resizing.
    {
        WriterPin live(&mainQueue);
        d::gpu.finish(live,cmd,d::db);
        CHECK(mainQueue.refs==2&&d::listMask.load());
        resized();
        CHECK(mainQueue.refs==1&&!d::listMask.load()&&l.refs==3&&r.refs==3);
        auto stale=inspect();
        CHECK(!stale.allowSample&&!stale.writesSubmitted[0]&&!stale.writesSubmitted[1]);
    }
    CHECK(!submit(q).allowSample&&!submit(q).allowSample&&submit(q).allowSample);
    // A replacement created while paused must release the old dormant
    // pin, but not the consumer's in-flight reference. Never pick the
    // latest candidate while both resource identities still exist.
    for(unsigned i=0;i<d::maxQuiet;++i)CHECK(!inspect().allowSample);
    reg(dev,spare,1824);
    for(unsigned i=0;i<2*d::maxQuiet;++i)CHECK(!inspect().allowSample);
    CHECK(l.refs==2&&spare.refs==2&&r.refs==3);
    left=&spare;
    CHECK(!submit(q).allowSample);
    d::destroy(dev,l.id());
    CHECK(!submit(q).allowSample&&!submit(q).allowSample);
    CHECK(submit(q).held[0].Get()==&spare);
    cancel();CHECK(!d::mask.load()&&!d::device.load()&&l.refs==2&&r.refs==2&&spare.refs==1);
    downstream={};CHECK(l.refs==1&&r.refs==1);
    d::db.request(dev,size,8,20);d::gpu.queue=q;d::dimensions.store(size);d::device.store(dev);
    reg(dev,l,1824);reg(dev,r,1826);CHECK(l.refs==2&&r.refs==2);
    d::destroyDevice(dev);CHECK(l.refs==1&&r.refs==1&&!d::device.load());
}
}
int main(){
    familyTags();
    std::puts("PASS family tag replay: delayed, early, duplicate, malformed, retired and wrapped slots");
    descriptors();history();events();replay();
    std::puts("PASS metadata-only eye probe: exact sizes, 1000ms history, serials, single device, destruction, duplicate/overflow, opaque barrier IDs, sampling disabled");
    gpu();
    std::puts("PASS opt-in D3D12 eye replay: ownership, submitted command lists, queue, three frames, pixel transitions, pause, resize and replacement");
}
