#pragma once
#include "private_planes.hpp"

namespace rcvr::readout {
// Separate stereo post-tonemap snapshot. The display atlas can be larger
// than Z/MV. A finished MONO backbuffer or an image with HUD is never input.
// The producer must prove the pass/queue/state before calling record().
struct ColorHandles {
    HANDLE color{},produced{},returned{};
    LUID adapter{};
    uint64_t generation{};
    UINT width{},height{};
    DXGI_FORMAT format{};
    void close(){
        for(auto h:{color,produced,returned})if(h)CloseHandle(h);
        *this={};
    }
};
struct ColorView {
    ID3D12Resource* color{};
    ID3D12Fence* produced{};
    uint64_t generation{},ordinal{};
    D3D12_RESOURCE_STATES state{planes::src};
};
namespace private_color {
using planes::Ref;
inline bool valid(uint64_t generation,UINT w,UINT h,DXGI_FORMAT format){
    return generation&&generation!=UINT64_MAX&&w&&!(w&1)&&h&&w<=16384&&h<=16384&&
        (format==DXGI_FORMAT_R8G8B8A8_UNORM||format==DXGI_FORMAT_R10G10B10A2_UNORM);
}
// Use an independent namespace but the SAME session, generation and slot as
// the plane transport. Keep the writer guard open while importing the three
// handles. Each named slot admits one writer and one reader.
struct Names {
    LONG64 token,generation;
    int slot;
    HANDLE writer{},reader{};
    wchar_t key[128]{};
    Names(LONG64 t,LONG64 g,int i):token(t),generation(g),slot(i){}
    Names(const Names&)=delete;
    Names& operator=(const Names&)=delete;
    ~Names(){
        if(reader)CloseHandle(reader);
        if(writer)CloseHandle(writer);
    }
    bool name(const wchar_t* suffix){
        auto n=std::swprintf(key,128,L"Local\\RCVR38-color-%lld-%lld-%d-%ls",token,generation,slot,suffix);
        return n>0&&n<128;
    }
    HRESULT reserve(bool reading){
        if(!name(L"writer"))return E_INVALIDARG;
        if(reading){
            writer=OpenEventW(SYNCHRONIZE,FALSE,key);
            if(!writer)return HRESULT_FROM_WIN32(GetLastError());
            auto status=WaitForSingleObject(writer,0);
            if(status!=WAIT_OBJECT_0)return status==WAIT_TIMEOUT?E_PENDING:E_FAIL;
            if(!name(L"reader"))return E_INVALIDARG;
        }
        auto& handle=reading?reader:writer;
        SetLastError(ERROR_SUCCESS);
        handle=CreateEventW(nullptr,TRUE,FALSE,key);
        auto error=GetLastError();
        if(!handle||error==ERROR_ALREADY_EXISTS)return error?HRESULT_FROM_WIN32(error):E_FAIL;
        return S_OK;
    }
};
struct Slot {
    std::unique_ptr<Names> names; // release last
    Ref<ID3D12Device> device;
    Ref<ID3D12Resource> color;
    Ref<ID3D12Fence> produced,returned;
    ColorHandles handles{};
    ~Slot(){handles.close();}
    HRESULT transfer(ColorHandles& h,Names* named,bool writing){
        if(h.color||h.produced||h.returned||(!named&&!writing))return E_INVALIDARG;
        const wchar_t* suffixes[]={L"image",L"produced",L"returned"};
        HANDLE* output[]={&h.color,&h.produced,&h.returned};
        ID3D12DeviceChild* input[]={color.Get(),produced.Get(),returned.Get()};
        for(unsigned i=0;i<3;++i){
            if(named&&!named->name(suffixes[i])){h.close();return E_INVALIDARG;}
            const auto* key=named?named->key:nullptr;
            HRESULT hr=writing?device->CreateSharedHandle(input[i],nullptr,GENERIC_ALL,key,output[i]):
                               device->OpenSharedHandleByName(key,GENERIC_ALL,output[i]);
            if(hr!=S_OK||!*output[i]){h.close();return FAILED(hr)?hr:E_FAIL;}
        }
        return S_OK;
    }
};
} // namespace private_color

// One private copy per ordinal. The caller serializes access, records
// OUTSIDE a render pass and notifies submitted only AFTER ExecuteCommandLists.
// Signal failure after execution cannot be treated as cancellation.
class PrivateColor {
    struct Slot:private_color::Slot {
        planes::Ref<ID3D12Resource> source;
        planes::Ref<ID3D12Device> facade;
        planes::Ref<ID3D12CommandQueue> queue;
        ID3D12GraphicsCommandList* list{}; // identity only
        uint64_t last{};
        bool attempted{},published{};
        void clear(){
            source.Reset();facade.Reset();queue.Reset();list=nullptr;
            attempted=published=false;
        }
    };
    std::unique_ptr<Slot> slot_;
public:
    PrivateColor()=default;
    PrivateColor(const PrivateColor&)=delete;
    PrivateColor& operator=(const PrivateColor&)=delete;
    ~PrivateColor(){if(retire()!=S_OK)(void)slot_.release();}
    HRESULT init(ID3D12Device* d,uint64_t generation,UINT width,UINT height,DXGI_FORMAT format){
        if(slot_||!d||d->GetNodeCount()!=1||!private_color::valid(generation,width,height,format))return E_INVALIDARG;
        std::unique_ptr<Slot> s(new(std::nothrow)Slot{});
        if(!s)return E_OUTOFMEMORY;
        s->device=d;
        s->handles={nullptr,nullptr,nullptr,d->GetAdapterLuid(),generation,width,height,format};
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;
        desc.Format=format;desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        auto hr=d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,planes::src,nullptr,IID_PPV_ARGS(&s->color));
        if(hr==S_OK)hr=d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&s->produced));
        if(hr==S_OK)hr=d->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&s->returned));
        if(hr==S_OK)slot_=std::move(s);
        return hr;
    }
    HRESULT share(ColorHandles& out)const{
        if(!slot_||slot_->names||out.color||out.produced||out.returned)return E_INVALIDARG;
        out=slot_->handles;
        return slot_->transfer(out,nullptr,true);
    }
    HRESULT shareNamed(LONG64 token,LONG64 generation,int slot){
        if(!slot_||slot_->names||token<=0||generation<=0||slot<0||
           uint64_t(generation)!=slot_->handles.generation)return E_INVALIDARG;
        std::unique_ptr<private_color::Names> names(new(std::nothrow) private_color::Names(token,generation,slot));
        if(!names)return E_OUTOFMEMORY;
        auto hr=names->reserve(false);
        if(hr!=S_OK)return hr;
        ColorHandles named=slot_->handles;
        hr=slot_->transfer(named,names.get(),true);
        if(hr!=S_OK)return hr;
        if(!SetEvent(names->writer)){hr=HRESULT_FROM_WIN32(GetLastError());named.close();return hr;}
        slot_->handles=named;
        slot_->names=std::move(names);
        return S_OK;
    }
    HRESULT poll(){
        if(!slot_||!slot_->list)return E_UNEXPECTED;
        auto& s=*slot_;
        if(!s.published)return E_PENDING;
        const auto done=s.produced->GetCompletedValue();
        if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(done!=s.last)return done<s.last?E_PENDING:E_UNEXPECTED;
        s.source.Reset();
        return S_OK;
    }
    bool reusable()const{
        return slot_&&(!slot_->list||(slot_->published&&slot_->produced->GetCompletedValue()==slot_->last&&
                slot_->returned->GetCompletedValue()==slot_->last));
    }
    HRESULT record(ID3D12GraphicsCommandList* cmd,uint64_t ordinal,ID3D12Resource* input,
                   D3D12_RESOURCE_STATES before,ID3D12Device* facade=nullptr,
                   ID3D12Device* native=nullptr,DXGI_FORMAT viewFormat=DXGI_FORMAT_UNKNOWN){
        if(!slot_||!cmd||!input||!ordinal||ordinal==UINT64_MAX)return E_INVALIDARG;
        auto& s=*slot_;
        auto* d=s.device.Get();
        if(((facade||native)&&native!=d)||!planes::belongs(d,cmd)||!planes::belongs(d,input,facade)||
           cmd->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||input==s.color.Get())return E_INVALIDARG;
        if(!reusable())return E_PENDING;
        if(ordinal<=s.last)return E_INVALIDARG;
        const auto desc=input->GetDesc();
        const auto& h=s.handles;
        const auto family=h.format==DXGI_FORMAT_R8G8B8A8_UNORM?DXGI_FORMAT_R8G8B8A8_TYPELESS:DXGI_FORMAT_R10G10B10A2_TYPELESS;
        if(!planes::shape(desc,h.width,h.height)||desc.MipLevels!=1||
           (desc.Format!=h.format&&desc.Format!=family)||
           (viewFormat==DXGI_FORMAT_UNKNOWN?desc.Format:viewFormat)!=h.format||
           (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))return E_INVALIDARG;
        if(before==D3D12_RESOURCE_STATE_RENDER_TARGET){
            if(!(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))return E_INVALIDARG;
        }else if(before!=planes::src){
            const auto shader=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            if((desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)||
               (before!=shader&&before!=planes::read&&before!=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE))return E_INVALIDARG;
        }
        s.clear();
        s.source=input;s.facade=facade;s.list=cmd;s.last=ordinal;
        D3D12_RESOURCE_BARRIER b[2]{};
        b[0].Transition={s.color.Get(),0,planes::src,planes::dst};
        b[1].Transition={input,0,before,planes::src};
        const UINT count=before==planes::src?1:2;
        cmd->ResourceBarrier(count,b);
        cmd->CopyResource(s.color.Get(),input);
        for(UINT i=0;i<count;++i)std::swap(b[i].Transition.StateBefore,b[i].Transition.StateAfter);
        cmd->ResourceBarrier(count,b);
        return S_OK;
    }
    HRESULT submitted(ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* cmd){
        if(!slot_||!cmd||slot_->list!=cmd||slot_->attempted)return E_INVALIDARG;
        auto& s=*slot_;
        s.attempted=true;
        if(!planes::direct(s.device.Get(),queue,s.facade.Get()))return E_INVALIDARG;
        s.queue=queue;
        auto hr=queue->Signal(s.produced.Get(),s.last);
        s.published=hr==S_OK;
        return hr;
    }
    HRESULT discardUnsubmitted(ID3D12GraphicsCommandList* cmd){
        if(!slot_||!cmd||slot_->list!=cmd||slot_->attempted)return E_INVALIDARG;
        slot_->clear(); // keep last, never reuse a cancelled ordinal
        return S_OK;
    }
    // A copy whose metadata was never advertised has no consumer. Only
    // release its references after the copy queue has reported completion.
    HRESULT dropUnannounced(){
        if(!slot_||!slot_->published)return E_INVALIDARG;
        auto hr=poll();
        if(hr==S_OK)slot_->clear();
        return hr;
    }
    HRESULT retire(){
        if(!slot_)return S_OK;
        if(!reusable())return E_PENDING;
        slot_.reset();
        return S_OK;
    }
};

class ColorReader {
    struct Slot:private_color::Slot {uint64_t held{};};
    std::unique_ptr<Slot> slot_;
public:
    ColorReader()=default;
    ColorReader(const ColorReader&)=delete;
    ColorReader& operator=(const ColorReader&)=delete;
    ~ColorReader(){if(retire()!=S_OK)(void)slot_.release();}
    HRESULT open(ID3D12Device* d,uint64_t generation,const ColorHandles& h){
        if(slot_||!d||d->GetNodeCount()!=1||generation!=h.generation||
           !private_color::valid(generation,h.width,h.height,h.format)||
           !h.color||!h.produced||!h.returned||h.produced==h.returned||
           h.color==h.produced||h.color==h.returned)return E_INVALIDARG;
        const auto luid=d->GetAdapterLuid();
        if(luid.LowPart!=h.adapter.LowPart||luid.HighPart!=h.adapter.HighPart)return E_INVALIDARG;
        std::unique_ptr<Slot> s(new(std::nothrow)Slot{});
        if(!s)return E_OUTOFMEMORY;
        s->device=d;s->handles.generation=generation;
        auto hr=d->OpenSharedHandle(h.color,IID_PPV_ARGS(&s->color));
        if(hr==S_OK)hr=d->OpenSharedHandle(h.produced,IID_PPV_ARGS(&s->produced));
        if(hr==S_OK)hr=d->OpenSharedHandle(h.returned,IID_PPV_ARGS(&s->returned));
        if(hr!=S_OK)return hr;
        auto desc=s->color->GetDesc();
        if(!planes::shape(desc,h.width,h.height)||desc.MipLevels!=1||desc.Format!=h.format||
           desc.Flags!=D3D12_RESOURCE_FLAG_NONE||s->produced.Get()==s->returned.Get())return E_INVALIDARG;
        slot_=std::move(s);
        return S_OK;
    }
    HRESULT openNamed(ID3D12Device* d,LONG64 token,LONG64 generation,int slot,LUID adapter,UINT w,UINT h,DXGI_FORMAT format){
        if(slot_||!d||token<=0||generation<=0||slot<0||!private_color::valid(generation,w,h,format))return E_INVALIDARG;
        std::unique_ptr<private_color::Names> names(new(std::nothrow) private_color::Names(token,generation,slot));
        if(!names)return E_OUTOFMEMORY;
        auto hr=names->reserve(true);
        if(hr!=S_OK)return hr;
        ColorHandles handles{nullptr,nullptr,nullptr,adapter,uint64_t(generation),w,h,format};
        private_color::Slot bridge{};bridge.device=d;
        hr=bridge.transfer(handles,names.get(),false);
        if(hr==S_OK)hr=open(d,generation,handles);
        handles.close();
        if(hr==S_OK)slot_->names=std::move(names);
        return hr;
    }
    HRESULT peek(uint64_t ordinal,ColorView& out)const{
        out={};
        if(!slot_||!ordinal||ordinal==UINT64_MAX)return E_INVALIDARG;
        auto& s=*slot_;
        if(s.held)return E_PENDING;
        const auto produced=s.produced->GetCompletedValue(),returned=s.returned->GetCompletedValue();
        if(produced==UINT64_MAX||returned==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(produced<ordinal)return E_PENDING;
        if(produced!=ordinal||returned>=ordinal)return E_INVALIDARG;
        out={s.color.Get(),s.produced.Get(),s.handles.generation,ordinal,planes::src};
        return S_OK;
    }
    HRESULT acquire(uint64_t ordinal,ColorView& out){
        auto hr=peek(ordinal,out);
        if(hr==S_OK)slot_->held=ordinal;
        return hr;
    }
    HRESULT releaseAfterGpuIdle(){
        if(!slot_||!slot_->held)return E_INVALIDARG;
        auto& s=*slot_;
        if(s.produced->GetCompletedValue()!=s.held)return E_UNEXPECTED;
        auto hr=s.returned->Signal(s.held);
        if(hr==S_OK)s.held=0;
        return hr;
    }
    HRESULT retire(){
        if(slot_&&slot_->held)return E_PENDING;
        slot_.reset();
        return S_OK;
    }
};
} // namespace rcvr::readout
