#pragma once
#include "vendor_direct.hpp"

// One small, versioned record per Direct slot. The producer publishes only
// after the post-UI marker and all three private copies are complete. Slot
// reuse is still governed by the returned D3D12 fences, never by this map.
namespace host {
class VendorWire {
    using Frame=DirectVendorFrame;
    struct Camera {
        double position[3];
        float axis[3][3],movement[3];
    };
    struct Payload {
        uint64_t session,serial;
        uint32_t width,height,format,layout,pose,flags,origin;
        float deltaMs;
        uint32_t rightX,w,h,atlasW,atlasH;
        familyPasses::Ticket z,mv,rgb;
        Frame::Pair pair;
        Camera eye[2];
    };
    struct alignas(8) Page {
        volatile LONG busy;
        uint32_t version,bytes;
        Payload body;
    };
    static_assert(std::is_trivially_copyable_v<Payload>&&sizeof(Page)<4096);
    static constexpr uint32_t schema=0x52435601;
    struct Try {
        Page* p;
        explicit Try(Page* ptr):p(InterlockedCompareExchange(&ptr->busy,1,0)==0?ptr:nullptr){}
        ~Try(){if(p)InterlockedExchange(&p->busy,0);}
        Try(const Try&)=delete;
    };
    HANDLE mapping_{};
    Page* page_{};
    uint64_t session_{},generation_{},last_{};
    bool writer_{};
    int slot_{};
    bool valid(const Frame& f)const noexcept{
        const auto& a=f.selection;
        const auto& k=a.z.frame;
        if(!k.source||k.source>0x7fffffffu||k.generation!=generation_||f.session!=session_||
           int((k.source-1)%rcvr::direct::ringSize)!=slot_||a.queue!=1||
           !familyPasses::validSelection(a)||!f.cameras.matches(a)||!f.finalSerial||
           f.finalSerial==a.z.serial||f.finalSerial==a.mv.serial||f.finalSerial==a.rgb.serial||
           f.width!=4224||f.height!=2376||f.format!=DXGI_FORMAT_R10G10B10A2_UNORM||
           !std::isfinite(f.deltaMs)||f.deltaMs<=0||f.deltaMs>100)return false;
        using O=rcvr::fg::metadata::world::Origin;
        for(unsigned i=0;i<2;++i){
            auto& w=f.world[i];
            if(w.origin<=O::invalid||w.origin>O::relativeZeroTile||w.origin!=f.world[0].origin||
               w.hasMovement!=f.world[0].hasMovement||
               std::memcmp(&w.observation,&f.cameras.eyes[i],sizeof(w.observation)))return false;
        }
        return true;
    }
public:
    VendorWire()=default;
    VendorWire(const VendorWire&)=delete;
    VendorWire& operator=(const VendorWire&)=delete;
    ~VendorWire(){if(page_)UnmapViewOfFile(page_);if(mapping_)CloseHandle(mapping_);}
    HRESULT open(LONG64 session,LONG64 gen,int slot,bool writer)noexcept{
        if(page_||session<=0||gen<=0||slot<0||slot>=rcvr::direct::ringSize)return E_INVALIDARG;
        wchar_t key[128]{};
        if(std::swprintf(key,128,L"Local\\RCVR40-stereo-%lld-%lld-%d",session,gen,slot)<=0)return E_INVALIDARG;
        SetLastError(0);
        auto map=writer?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Page),key):
            OpenFileMappingW(FILE_MAP_WRITE|FILE_MAP_READ,FALSE,key);
        DWORD err=GetLastError();
        if(!map)return !writer&&err==ERROR_FILE_NOT_FOUND?E_PENDING:(err?HRESULT_FROM_WIN32(err):E_FAIL);
        if(writer&&err==ERROR_ALREADY_EXISTS){CloseHandle(map);return HRESULT_FROM_WIN32(err);}
        page_=static_cast<Page*>(MapViewOfFile(map,FILE_MAP_WRITE|FILE_MAP_READ,0,0,sizeof(Page)));
        if(!page_){err=GetLastError();CloseHandle(map);return err?HRESULT_FROM_WIN32(err):E_FAIL;}
        mapping_=map;session_=session;generation_=gen;slot_=slot;writer_=writer;
        return S_OK;
    }
    HRESULT publish(const Frame& f,uint32_t pose)noexcept{
        if(!writer_||!page_||!pose||!valid(f)||f.selection.z.frame.source<=last_)return E_INVALIDARG;
        const auto& a=f.selection;
        auto& m=a.scene;
        Payload b{};
        b.session=session_;b.serial=f.finalSerial;b.width=f.width;b.height=f.height;b.format=f.format;
        b.layout=uint32_t(m.layout);b.pose=pose;b.flags=uint32_t(f.cut)|(uint32_t(a.reset)<<1)|(uint32_t(f.world[0].hasMovement)<<2);
        b.origin=uint32_t(f.world[0].origin);b.deltaMs=f.deltaMs;
        b.rightX=m.x;b.w=m.width;b.h=m.height;b.atlasW=m.atlasWidth;b.atlasH=m.atlasHeight;
        b.z=a.z;b.mv=a.mv;b.rgb=a.rgb;b.pair=f.cameras;
        for(int i=0;i<2;++i){
            auto& t=b.eye[i];auto& u=f.world[i];
            std::memcpy(t.position,u.position,sizeof(t.position));std::memcpy(t.axis,u.axis,sizeof(t.axis));
            if(u.hasMovement)std::memcpy(t.movement,u.movement,sizeof(t.movement));
        }
        Try lock(page_);if(!lock.p)return E_PENDING;
        page_->body=b;page_->bytes=sizeof(b);page_->version=schema;
        last_=b.z.frame.source;
        return S_OK;
    }
    // Ordinal only. This never approves a render, it lets a reader return
    // an unused slot after Direct has definitively skipped that source.
    HRESULT latest(uint64_t& ordinal)const noexcept{
        ordinal=0;
        if(!page_||writer_)return E_INVALIDARG;
        Try lock(page_);if(!lock.p)return E_PENDING;
        if(!page_->version)return S_FALSE;
        if(page_->version!=schema||page_->bytes!=sizeof(Payload))return E_INVALIDARG;
        const auto& b=page_->body;
        const auto& f=b.z.frame;
        if(b.session!=session_||f.generation!=generation_||!f.source||f.source>0x7fffffffu||
           int((f.source-1)%rcvr::direct::ringSize)!=slot_)return E_INVALIDARG;
        ordinal=f.source;return S_OK;
    }
    HRESULT read(uint64_t source,uint32_t pose,Frame& result)const noexcept{
        result={};
        if(!page_||writer_||!pose||!source||source>0x7fffffff||
           int((source-1)%rcvr::direct::ringSize)!=slot_)return E_INVALIDARG;
        Payload b{};
        {
            Try lock(page_);if(!lock.p||!page_->version)return E_PENDING;
            if(page_->version!=schema||page_->bytes!=sizeof(b))return E_INVALIDARG;
            b=page_->body;
        }
        if(b.z.frame.source<source)return E_PENDING;
        if(b.z.frame.source!=source||b.session!=session_||b.pose!=pose||b.flags>7||
           (b.layout!=unsigned(rcvr::trace::Layout::sixTargets)&&
            b.layout!=unsigned(rcvr::trace::Layout::separateVelocity)))return E_INVALIDARG;
        Frame f{};auto& a=f.selection;
        a.scene={b.z.serial,b.mv.serial,b.rgb.serial,b.rightX,b.w,b.h,b.atlasW,b.atlasH,rcvr::trace::Layout(b.layout),false};
        a.z=b.z;a.mv=b.mv;a.rgb=b.rgb;a.queue=1;a.reset=bool(b.flags&2);
        f.cameras=b.pair;f.finalSerial=b.serial;f.session=b.session;f.width=b.width;f.height=b.height;
        f.format=b.format;f.deltaMs=b.deltaMs;f.cut=bool(b.flags&1);
        for(int i=0;i<2;++i){
            auto& t=f.world[i];auto& u=b.eye[i];
            t.observation=b.pair.eyes[i];t.origin=rcvr::fg::metadata::world::Origin(b.origin);t.hasMovement=bool(b.flags&4);
            std::memcpy(t.position,u.position,sizeof(t.position));std::memcpy(t.axis,u.axis,sizeof(t.axis));
            std::memcpy(t.movement,u.movement,sizeof(t.movement));
        }
        if(!valid(f))return E_INVALIDARG;
        result=f;return S_OK;
    }
};
}
