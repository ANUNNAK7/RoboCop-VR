#pragma once
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <cwchar>
#include <memory>
#include <new>
#include <utility>

namespace rcvr::readout {
// One writer and one reader on a single adapter. Handles are unnamed NT
// handles in the calling process. Only duplicate them to the intended peer.
struct PlaneHandles {
    HANDLE depth{},velocity{},produced{},returned{};
    LUID adapter{};
    UINT width{},height{};
    void close() {
        for (auto h : {depth,velocity,produced,returned}) if (h) CloseHandle(h);
        *this = {};
    }
};
struct PlaneView {
    ID3D12Resource* depth{};
    ID3D12Resource* velocity{};
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    uint64_t ordinal{};
    ID3D12Fence* produced{};
};
namespace planes {
template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
inline constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
inline constexpr auto src = D3D12_RESOURCE_STATE_COPY_SOURCE;
inline constexpr auto dst = D3D12_RESOURCE_STATE_COPY_DEST;
inline constexpr auto common = D3D12_RESOURCE_STATE_COMMON;
inline bool belongs(ID3D12Device* d,ID3D12DeviceChild* r,ID3D12Device* facade = nullptr) {
    Ref<ID3D12Device> owner;
    return r && SUCCEEDED(r->GetDevice(IID_PPV_ARGS(&owner))) && owner
        && (owner.Get() == d || owner.Get() == facade);
}
inline bool direct(ID3D12Device* d,ID3D12CommandQueue* q,ID3D12Device* facade = nullptr) {
    return belongs(d,q,facade) && q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT;
}
inline bool shape(const D3D12_RESOURCE_DESC& d,UINT w,UINT h) {
    return d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.Width == w && d.Height == h
        && d.MipLevels >= 1 && d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1 && !d.SampleDesc.Quality;
}
inline HRESULT passed(ID3D12Fence* f,uint64_t value) {
    const auto done = f->GetCompletedValue();
    if (done == UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
    return done >= value ? S_OK : E_PENDING;
}
// Scope names to a Direct session, ring generation and slot. The writer
// event is signalled only after all four names exist. The reader retains
// that event to prevent a teardown/republication race across four opens.
struct Names {
    PlaneHandles handles;
    HANDLE writer{},reader{};
    wchar_t key[128]{};
    LONG64 token,generation;
    int slot;
    Names(LONG64 t,LONG64 g,int i) : token(t),generation(g),slot(i) {}
    Names(const Names&) = delete;
    Names& operator=(const Names&) = delete;
    ~Names() {
        handles.close();
        if (reader) CloseHandle(reader);
        if (writer) CloseHandle(writer);
    }
    bool name(const wchar_t* suffix) {
        const auto n = std::swprintf(key,128,L"Local\\RCVR38-vendor-%lld-%lld-%d-%ls",
                                      token,generation,slot,suffix);
        return n > 0 && n < 128;
    }
    HRESULT reserve(bool reading) {
        if (!name(reading ? L"reader" : L"writer")) return E_INVALIDARG;
        auto& handle = reading ? reader : writer;
        SetLastError(ERROR_SUCCESS);
        handle = CreateEventW(nullptr,TRUE,FALSE,key);
        const auto error = GetLastError();
        if (!handle || error == ERROR_ALREADY_EXISTS)
            return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
        return S_OK;
    }
    HRESULT openWriter() {
        if (!name(L"writer")) return E_INVALIDARG;
        writer = OpenEventW(SYNCHRONIZE,FALSE,key);
        if (!writer) return HRESULT_FROM_WIN32(GetLastError());
        const auto ready = WaitForSingleObject(writer,0);
        if (ready != WAIT_OBJECT_0) return ready == WAIT_TIMEOUT ? E_PENDING : E_FAIL;
        return reserve(true);
    }
    HRESULT transfer(ID3D12Device* d,ID3D12DeviceChild* const* objects) {
        constexpr const wchar_t* suffixes[]{L"depth",L"velocity",L"produced",L"returned"};
        HANDLE* out[]{&handles.depth,&handles.velocity,&handles.produced,&handles.returned};
        for (unsigned i = 0; i != 4; ++i) {
            if (!name(suffixes[i])) return E_INVALIDARG;
            const auto hr = objects ? d->CreateSharedHandle(objects[i],nullptr,GENERIC_ALL,key,out[i])
                                    : d->OpenSharedHandleByName(key,GENERIC_ALL,out[i]);
            if (FAILED(hr)) return hr;
            if (hr != S_OK || !*out[i]) return E_FAIL;
        }
        return S_OK;
    }
};
struct Resources {
    std::unique_ptr<Names> names; // release last, after imported COM objects
    Ref<ID3D12Device> device;
    Ref<ID3D12Resource> depth,velocity;
    Ref<ID3D12Fence> produced,returned;
    UINT w{},h{};
};
} // namespace planes

// Externally serialized. Record only on a native DIRECT list OUTSIDE a
// render pass, with proven unsplit legacy states for subresource zero. Never
// replay or reset a list until its submission or cancellation is accounted for.
class PrivatePlanes {
    using RefResource = planes::Ref<ID3D12Resource>;
    struct Entry {
        RefResource source;
        ID3D12GraphicsCommandList* list{}; // Identity only, never dereferenced.
        bool attempted{}, sent{};
    };
    struct Slot : planes::Resources {
        RefResource scratch;
        planes::Ref<ID3D12Fence> written;
        planes::Ref<ID3D12CommandQueue> queue;
        planes::Ref<ID3D12Device> facade;
        Entry entry[2];
        uint64_t ordinal{},last{},serial{};
        bool published{},cancelled{};
        void clear() {
            entry[0] = entry[1] = {};
            queue.Reset();
            facade.Reset();
            ordinal = 0;
            published = cancelled = false;
        }
    };
    std::unique_ptr<Slot> slot_;
    static HRESULT shareOne(ID3D12Device* d,ID3D12DeviceChild* r,HANDLE& h) {
        return d->CreateSharedHandle(r,nullptr,GENERIC_ALL,nullptr,&h);
    }
    static void copy(ID3D12GraphicsCommandList* cmd,Slot& s,bool depth,ID3D12Resource* input,
                     D3D12_RESOURCE_STATES state,D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout) {
        using namespace planes;
        auto* output = depth ? s.depth.Get() : s.velocity.Get();
        D3D12_RESOURCE_BARRIER b[3]{};
        b[0].Transition = {input,0,state,src};
        b[1].Transition = {output,0,read,dst};
        b[2].Transition = {s.scratch.Get(),0,common,dst};
        cmd->ResourceBarrier(depth ? 3 : 2,b);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource = input;
        to.pResource = output;
        // Full subresource 0 (mip 0, slice 0, plane 0). Never copy stencil.
        if (depth) {
            // Microsoft's planar DDI defines the placed depth plane as 32-bit
            // R32_TYPELESS-family elements. Keep it entirely in DEFAULT memory.
            // No direct R32G8X24 -> R32_FLOAT texture reinterpretation.
            D3D12_TEXTURE_COPY_LOCATION buffer{};
            buffer.pResource = s.scratch.Get();
            buffer.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            buffer.PlacedFootprint = layout;
            cmd->CopyTextureRegion(&buffer,0,0,0,&from,nullptr);
            b[2].Transition = {s.scratch.Get(),0,dst,src};
            cmd->ResourceBarrier(1,&b[2]);
            buffer.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
            cmd->CopyTextureRegion(&to,0,0,0,&buffer,nullptr);
            b[2].Transition = {s.scratch.Get(),0,src,common};
        } else cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        std::swap(b[0].Transition.StateBefore,b[0].Transition.StateAfter);
        std::swap(b[1].Transition.StateBefore,b[1].Transition.StateAfter);
        cmd->ResourceBarrier(depth ? 3 : 2,b);
    }
public:
    PrivatePlanes() = default;
    PrivatePlanes(const PrivatePlanes&) = delete;
    PrivatePlanes& operator=(const PrivatePlanes&) = delete;
    ~PrivatePlanes() {
        // Caller must drain the slot before unload. Do not free GPU work on
        // behalf of an untracked or still-consuming queue.
        if (slot_ && !reusable()) (void)slot_.release();
    }
    HRESULT init(ID3D12Device* d,UINT w,UINT h) {
        if (slot_ || !d || d->GetNodeCount() != 1 || !w || !h || w > 16384 || h > 16384) return E_INVALIDARG;
        std::unique_ptr<Slot> s(new (std::nothrow) Slot{});
        if (!s) return E_OUTOFMEMORY;
        s->device = d; s->w = w; s->h = h;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = w; desc.Height = h;
        desc.MipLevels = desc.DepthOrArraySize = 1;
        desc.SampleDesc.Count = 1;
        for (auto* tex : {std::addressof(s->depth),std::addressof(s->velocity)}) {
            desc.Format = tex == std::addressof(s->depth) ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16G16B16A16_UNORM;
            auto hr = d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,planes::read,nullptr,
                IID_PPV_ARGS(tex->GetAddressOf()));
            if (FAILED(hr)) return hr;
        }
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.Width = ((uint64_t(w)*4+511)&~uint64_t(511))*h;
        desc.Height = 1;
        auto hr = d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,planes::common,nullptr,
            IID_PPV_ARGS(&s->scratch));
        if (FAILED(hr)) return hr;
        for (auto* f : {std::addressof(s->written),std::addressof(s->produced),std::addressof(s->returned)}) {
            hr = d->CreateFence(0,f == std::addressof(s->written) ? D3D12_FENCE_FLAG_NONE : D3D12_FENCE_FLAG_SHARED,
                                IID_PPV_ARGS(f->GetAddressOf()));
            if (FAILED(hr)) return hr;
        }
        slot_ = std::move(s);
        return S_OK;
    }
    HRESULT share(PlaneHandles& h) const {
        if (!slot_ || h.depth || h.velocity || h.produced || h.returned) return E_INVALIDARG;
        auto& s = *slot_;
        auto* d = s.device.Get();
        h.adapter = d->GetAdapterLuid();
        h.width = s.w; h.height = s.h;
        auto hr = shareOne(d,s.depth.Get(),h.depth);
        if (SUCCEEDED(hr)) hr = shareOne(d,s.velocity.Get(),h.velocity);
        if (SUCCEEDED(hr)) hr = shareOne(d,s.produced.Get(),h.produced);
        if (SUCCEEDED(hr)) hr = shareOne(d,s.returned.Get(),h.returned);
        if (FAILED(hr)) h.close();
        return hr;
    }
    // Keep the names alive across frames. Advertise the key to the host only
    // on S_OK. A second writer must start a fresh generation.
    HRESULT shareNamed(LONG64 token,LONG64 generation,int slot) {
        if (!slot_ || token <= 0 || generation <= 0 || slot < 0) return E_INVALIDARG;
        auto& s = *slot_;
        if (s.names) return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        std::unique_ptr<planes::Names> names(new (std::nothrow) planes::Names(token,generation,slot));
        if (!names) return E_OUTOFMEMORY;
        auto hr = names->reserve(false);
        if (FAILED(hr)) return hr;
        ID3D12DeviceChild* objects[]{s.depth.Get(),s.velocity.Get(),s.produced.Get(),s.returned.Get()};
        hr = names->transfer(s.device.Get(),objects);
        if (FAILED(hr)) return hr;
        if (!SetEvent(names->writer)) return HRESULT_FROM_WIN32(GetLastError());
        s.names = std::move(names);
        return S_OK;
    }
    HRESULT poll() {
        if (!slot_ || !slot_->ordinal) return E_UNEXPECTED;
        if (!slot_->published) return E_PENDING;
        auto hr = planes::passed(slot_->produced.Get(),slot_->ordinal);
        if (hr == S_OK) for (auto& e : slot_->entry) e.source.Reset();
        return hr;
    }
    bool reusable() const {
        if (!slot_) return false;
        auto& s = *slot_;
        return !s.ordinal || (s.published && planes::passed(s.produced.Get(),s.ordinal) == S_OK
            && planes::passed(s.returned.Get(),s.ordinal) == S_OK);
    }
    HRESULT record(ID3D12GraphicsCommandList* cmd,uint64_t ordinal,ID3D12Resource* resource,
                   D3D12_RESOURCE_STATES proven,DXGI_FORMAT viewFormat = DXGI_FORMAT_UNKNOWN,
                   ID3D12Device* facade = nullptr,ID3D12Device* native = nullptr) {
        if (!slot_ || !cmd || !ordinal || ordinal == UINT64_MAX || !resource) return E_INVALIDARG;
        auto& s = *slot_;
        auto* d = s.device.Get();
        const bool depth = proven == D3D12_RESOURCE_STATE_DEPTH_WRITE;
        if ((!depth && proven != D3D12_RESOURCE_STATE_RENDER_TARGET) || (facade && native != d)
            || (native && native != d) || !planes::belongs(d,cmd) || !planes::belongs(d,resource,facade)
            || cmd->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        if (s.ordinal && reusable()) s.clear();
        if (s.published || s.cancelled || (s.ordinal && s.ordinal != ordinal)) return E_PENDING;
        if ((!s.ordinal && ordinal <= s.last) || (s.facade && facade && s.facade.Get() != facade)) return E_INVALIDARG;
        auto& entry = s.entry[depth ? 0 : 1];
        if (entry.list) return E_PENDING;
        auto desc = resource->GetDesc();
        if (!planes::shape(desc,s.w,s.h)) return E_INVALIDARG;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        if (depth) {
            if ((desc.Format != DXGI_FORMAT_D32_FLOAT_S8X24_UINT && desc.Format != DXGI_FORMAT_R32G8X24_TYPELESS)
                || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)
                || (viewFormat != DXGI_FORMAT_UNKNOWN && viewFormat != DXGI_FORMAT_D32_FLOAT_S8X24_UINT))
                return E_INVALIDARG;
            UINT rows{};
            UINT64 bytes{},total{};
            d->GetCopyableFootprints(&desc,0,1,0,&layout,&rows,&bytes,&total);
            auto& f = layout.Footprint;
            if (layout.Offset || rows != s.h || f.Height != s.h || f.Width != s.w || f.Depth != 1
                || (f.Format != DXGI_FORMAT_R32_TYPELESS && f.Format != DXGI_FORMAT_R32_FLOAT)
                || bytes != s.w*4 || f.RowPitch < bytes || f.RowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT
                || total < uint64_t(rows-1)*f.RowPitch+bytes || total > s.scratch->GetDesc().Width)
                return E_NOTIMPL;
        } else {
            constexpr auto fmt = DXGI_FORMAT_R16G16B16A16_UNORM;
            if ((desc.Format != fmt && desc.Format != DXGI_FORMAT_R16G16B16A16_TYPELESS)
                || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)
                || (viewFormat == DXGI_FORMAT_UNKNOWN ? desc.Format : viewFormat) != fmt) return E_INVALIDARG;
        }
        s.last = s.ordinal = ordinal;
        if (facade) s.facade = facade;
        entry.source = resource;
        entry.list = cmd;
        copy(cmd,s,depth,resource,proven,layout);
        return S_OK;
    }
    // AFTER ExecuteCommandLists. Call once per distinct recorded list on
    // the same DIRECT queue. A partial write never advances the shared fence.
    HRESULT submitted(ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* cmd) {
        if (!slot_ || !cmd || !queue) return E_INVALIDARG;
        auto& s = *slot_;
        bool found = false;
        for (auto& e : s.entry) if (e.list == cmd && !e.sent) e.attempted = found = true;
        if (!found || (s.queue && s.queue.Get() != queue) ||
            !planes::direct(s.device.Get(),queue,s.facade.Get())) return E_INVALIDARG;
        s.queue = queue;
        if (s.serial >= UINT64_MAX-1) return E_FAIL;
        auto hr = queue->Signal(s.written.Get(),s.serial+1);
        if (FAILED(hr)) return hr;
        ++s.serial;
        for (auto& e : s.entry) if (e.list == cmd) e.sent = true;
        if (s.entry[0].sent && s.entry[1].sent && !s.cancelled) {
            hr = queue->Signal(s.produced.Get(),s.ordinal);
            s.published = SUCCEEDED(hr);
            return hr;
        }
        return S_FALSE;
    }
    // Only for lists the caller has actually discarded BEFORE execution.
    HRESULT discardUnsubmitted(ID3D12GraphicsCommandList* cmd) {
        if (!slot_ || !cmd || slot_->published) return E_INVALIDARG;
        bool found = false;
        for (auto& e : slot_->entry) if (e.list == cmd && !e.attempted) { e = {}; found = true; }
        if (!found) return E_INVALIDARG;
        slot_->cancelled = true;
        return S_OK;
    }
    // Complete a partial/cancelled pair only when every remaining list has
    // been positively accounted for. The skipped ordinal cannot be reused.
    HRESULT abandon() {
        if (!slot_ || !slot_->ordinal || slot_->published) return E_INVALIDARG;
        auto& s = *slot_;
        s.cancelled = true;
        for (auto& e : s.entry) if (e.list && !e.sent) return E_PENDING;
        const auto hr = planes::passed(s.written.Get(),s.serial);
        if (hr == S_OK) s.clear();
        return hr;
    }
    HRESULT dropUnannounced(){
        if(!slot_||!slot_->ordinal)return E_INVALIDARG;
        if(!slot_->published)return abandon();
        auto hr=poll();
        if(hr==S_OK)slot_->clear();
        return hr;
    }
    HRESULT retire() {
        if (!slot_) return S_OK;
        if (!reusable()) return E_PENDING;
        slot_.reset();
        return S_OK;
    }
};

class PlaneReader {
    struct Slot : planes::Resources {
        uint64_t held{};
        bool signalled{};
    };
    std::unique_ptr<Slot> slot_;
public:
    PlaneReader() = default;
    PlaneReader(const PlaneReader&) = delete;
    PlaneReader& operator=(const PlaneReader&) = delete;
    ~PlaneReader() { if (retire() != S_OK) (void)slot_.release(); }
    HRESULT open(ID3D12Device* d,const PlaneHandles& h) {
        if (slot_ || !d || !h.depth || !h.velocity || !h.produced || !h.returned || !h.width || !h.height
            || h.produced == h.returned || h.depth == h.velocity) return E_INVALIDARG;
        const auto luid = d->GetAdapterLuid();
        if (luid.LowPart != h.adapter.LowPart || luid.HighPart != h.adapter.HighPart) return E_INVALIDARG;
        std::unique_ptr<Slot> s(new (std::nothrow) Slot{});
        if (!s) return E_OUTOFMEMORY;
        s->device = d; s->w = h.width; s->h = h.height;
        auto hr = d->OpenSharedHandle(h.depth,IID_PPV_ARGS(&s->depth));
        if (SUCCEEDED(hr)) hr = d->OpenSharedHandle(h.velocity,IID_PPV_ARGS(&s->velocity));
        if (SUCCEEDED(hr)) hr = d->OpenSharedHandle(h.produced,IID_PPV_ARGS(&s->produced));
        if (SUCCEEDED(hr)) hr = d->OpenSharedHandle(h.returned,IID_PPV_ARGS(&s->returned));
        if (FAILED(hr)) return hr;
        for (auto* tex : {s->depth.Get(),s->velocity.Get()}) {
            auto desc = tex->GetDesc();
            auto fmt = tex == s->depth.Get() ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16G16B16A16_UNORM;
            if (!planes::shape(desc,s->w,s->h) || desc.MipLevels != 1 || desc.Format != fmt
                || (desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return E_INVALIDARG;
        }
        slot_ = std::move(s);
        return S_OK;
    }
    HRESULT openNamed(ID3D12Device* d,LONG64 token,LONG64 generation,int slot,LUID adapter,UINT width,UINT height) {
        if (slot_ || !d || token <= 0 || generation <= 0 || slot < 0 ||
            !width || !height || width > 16384 || height > 16384) return E_INVALIDARG;
        const auto luid = d->GetAdapterLuid();
        if (luid.LowPart != adapter.LowPart || luid.HighPart != adapter.HighPart) return E_INVALIDARG;
        std::unique_ptr<planes::Names> names(new (std::nothrow) planes::Names(token,generation,slot));
        if (!names) return E_OUTOFMEMORY;
        auto hr = names->openWriter();
        if (FAILED(hr)) return hr;
        hr = names->transfer(d,nullptr);
        if (FAILED(hr)) return hr;
        names->handles.adapter = adapter;
        names->handles.width = width;
        names->handles.height = height;
        hr = open(d,names->handles);
        if (hr != S_OK) return hr;
        names->handles.close();
        slot_->names = std::move(names);
        return S_OK;
    }
    bool idle() const {
        return slot_ && (!slot_->held || (slot_->signalled &&
            planes::passed(slot_->returned.Get(),slot_->held) == S_OK));
    }
    HRESULT acquire(uint64_t ordinal,PlaneView& out) {
        out = {};
        if (!slot_ || !ordinal || ordinal == UINT64_MAX) return E_INVALIDARG;
        if (!idle()) return E_PENDING;
        auto& s = *slot_;
        auto ready = s.produced->GetCompletedValue(), returned = s.returned->GetCompletedValue();
        if (ready == UINT64_MAX || returned == UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if (ready < ordinal) return E_PENDING;
        if (ready != ordinal || returned >= ordinal) return E_INVALIDARG;
        s.held = ordinal;
        s.signalled = false;
        out = {s.depth.Get(),s.velocity.Get(),planes::read,ordinal,s.produced.Get()};
        return S_OK;
    }
    // Called after the reader submitted all its input reads on this queue.
    HRESULT submitted(ID3D12CommandQueue* queue) {
        if (!slot_ || !slot_->held || slot_->signalled || !planes::direct(slot_->device.Get(),queue))
            return E_INVALIDARG;
        auto hr = queue->Signal(slot_->returned.Get(),slot_->held);
        slot_->signalled = SUCCEEDED(hr);
        return hr;
    }
    // Only after an independently verified consumer fence (or no read was
    // submitted). Never use this to acknowledge work still in flight.
    HRESULT releaseAfterGpuIdle() {
        if (!slot_ || !slot_->held || slot_->signalled) return E_INVALIDARG;
        auto hr = slot_->returned->Signal(slot_->held);
        slot_->signalled = SUCCEEDED(hr);
        return hr;
    }
    HRESULT retire() {
        if (!slot_) return S_OK;
        if (!idle()) return E_PENDING;
        slot_.reset();
        return S_OK;
    }
};
} // namespace rcvr::readout
