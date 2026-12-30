#pragma once
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <string>

namespace rcvr::readout {
struct Metadata {
    UINT width{}, height{}, pitch{}, rowBytes{}, pixelBytes{}, channels{};
    DXGI_FORMAT resourceFormat{}, viewFormat{}, copyFormat{};
    D3D12_RESOURCE_STATES state{};
    const char* dtype{}; // little-endian NumPy scalar, depth in the first component
};

// One-shot on a known, open native DIRECT list OUTSIDE a render pass. The
// caller proves subresource 0 is in the supplied legacy state, with no pending
// split transition, alias or list replay. Never infer it just from a view.
// Serialize calls externally, without holding locks needed by ReShade events.
class Capture {
    template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
    struct Pending {
        Ref<ID3D12Device> device;
        Ref<ID3D12Resource> source, buffer;
        Ref<ID3D12Fence> fence;
        Ref<ID3D12CommandQueue> queue;
        Metadata info{};
        bool submitted{}, signalled{};
    };
    std::unique_ptr<Pending> job_;
    static bool belongs(ID3D12Device* d, ID3D12DeviceChild* r, ID3D12Device* facade=nullptr) {
        Ref<ID3D12Device> owner;
        return r && SUCCEEDED(r->GetDevice(IID_PPV_ARGS(&owner))) && (owner.Get() == d || (facade && owner.Get() == facade));
    }
    static HRESULT ioError() {
        auto e = GetLastError();
        return e ? HRESULT_FROM_WIN32(e) : E_FAIL;
    }
    static HRESULT write(HANDLE f,const void* bytes,DWORD count) {
        DWORD written{};
        if (!WriteFile(f,bytes,count,&written,nullptr)) return ioError();
        return written == count ? S_OK : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
    }
    static HRESULT dump(Pending& p,const std::wstring& raw,const std::wstring& meta) {
        const auto& m = p.info;
        char json[640]{};
        const int n = std::snprintf(json,sizeof(json),
            "{\"width\":%u,\"height\":%u,\"pitch\":%u,\"rowBytes\":%u,\"pixelBytes\":%u,"
            "\"channels\":%u,\"dtype\":\"%s\",\"resourceFormat\":%u,\"viewFormat\":%u,"
            "\"copyFormat\":%u,\"subresource\":0,\"plane\":0,\"sourceState\":%u}\n",
            m.width,m.height,m.pitch,m.rowBytes,m.pixelBytes,m.channels,m.dtype,unsigned(m.resourceFormat),
            unsigned(m.viewFormat),unsigned(m.copyFormat),unsigned(m.state));
        if (n <= 0 || size_t(n) >= sizeof(json)) return E_FAIL;
        D3D12_RANGE read{0,SIZE_T(m.pitch)*(m.height-1)+m.rowBytes}, empty{0,0};
        void* data = nullptr;
        auto hr = p.buffer->Map(0,&read,&data);
        if (FAILED(hr)) return hr;
        HANDLE file = CreateFileW(raw.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file == INVALID_HANDLE_VALUE) hr = ioError();
        else {
            // Never disclose GPU row padding. Preserve pitch including the
            // final row, using zeros instead of undefined bytes.
            // Planar depth/stencil may use a 512-byte pitch alignment.
            constexpr unsigned char pad[2 * D3D12_TEXTURE_DATA_PITCH_ALIGNMENT]{};
            auto* start = static_cast<const unsigned char*>(data);
            if (m.pitch == m.rowBytes) hr = write(file,start,m.height*m.pitch);
            else for (unsigned y = 0; y != m.height && SUCCEEDED(hr); ++y) {
                hr = write(file,start+SIZE_T(y)*m.pitch,m.rowBytes);
                if (SUCCEEDED(hr)) hr = write(file,pad,m.pitch-m.rowBytes);
            }
            if (!CloseHandle(file) && SUCCEEDED(hr)) hr = ioError();
        }
        p.buffer->Unmap(0,&empty);
        if (FAILED(hr)) return hr;
        file = CreateFileW(meta.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file == INVALID_HANDLE_VALUE) return ioError();
        hr = write(file,json,DWORD(n));
        if (!CloseHandle(file) && SUCCEEDED(hr)) hr = ioError();
        return hr;
    }
public:
    Capture() = default;
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    ~Capture() {
        // The addon must retain the object until retire(). Leaking a single
        // orphan is safer than freeing a live target if it is unloaded early.
        if (job_ && poll() != S_OK) (void)job_.release();
    }
    bool busy() const { return bool(job_); }
    const Metadata* metadata() const { return job_ ? &job_->info : nullptr; }
    HRESULT record(ID3D12GraphicsCommandList* cmd,ID3D12Resource* resource,
                   D3D12_RESOURCE_STATES proven,DXGI_FORMAT viewFormat = DXGI_FORMAT_UNKNOWN,
                   ID3D12Device* facade = nullptr,ID3D12Device* native = nullptr) {
        if (job_) return E_PENDING;
        const bool depth = proven == D3D12_RESOURCE_STATE_DEPTH_WRITE;
        if (!cmd || !resource || (!depth && proven != D3D12_RESOURCE_STATE_RENDER_TARGET)
            || cmd->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        std::unique_ptr<Pending> p(new (std::nothrow) Pending{});
        if (!p) return E_OUTOFMEMORY;
        auto hr = cmd->GetDevice(IID_PPV_ARGS(&p->device));
        if (FAILED(hr)) return hr;
        auto* d = p->device.Get();
        // ReShade can return its device proxy for resource->GetDevice but
        // the original device for list->GetDevice. The optional pair comes
        // directly from the same command-list owner in the QA build.
        if (!d || d->GetNodeCount()!=1 || (facade && d!=native) || !belongs(d,resource,facade))
            return DXGI_ERROR_INVALID_CALL;
        const auto desc = resource->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !desc.Width || !desc.Height
            || desc.DepthOrArraySize != 1 || desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality
            || !desc.MipLevels || desc.Width > 16384 || desc.Height > 16384) return E_INVALIDARG;
        auto fmt = viewFormat == DXGI_FORMAT_UNKNOWN ? desc.Format : viewFormat;
        if (depth) {
            if (desc.Format != DXGI_FORMAT_D32_FLOAT_S8X24_UINT && desc.Format != DXGI_FORMAT_R32G8X24_TYPELESS)
                return E_INVALIDARG;
            if (viewFormat == DXGI_FORMAT_UNKNOWN) fmt = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
            if (fmt != DXGI_FORMAT_D32_FLOAT_S8X24_UINT || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
                return E_INVALIDARG;
        } else if ((fmt == DXGI_FORMAT_R11G11B10_FLOAT || fmt == DXGI_FORMAT_R10G10B10A2_UNORM)) {
            if (desc.Format != fmt || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
        } else if ((fmt != DXGI_FORMAT_R16G16B16A16_FLOAT && fmt != DXGI_FORMAT_R16G16B16A16_UNORM)
            || (desc.Format != fmt && desc.Format != DXGI_FORMAT_R16G16B16A16_TYPELESS)
            || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT rows{};
        UINT64 bytes{}, total{};
        d->GetCopyableFootprints(&desc,0,1,0,&layout,&rows,&bytes,&total);
        auto& f = layout.Footprint;
        if (total == UINT64_MAX || !total || layout.Offset || rows != desc.Height || f.Width != desc.Width
            || f.Height != rows || f.Depth != 1 || !bytes || bytes > f.RowPitch
            || f.RowPitch-bytes >= (depth ? 2 : 1)*D3D12_TEXTURE_DATA_PITCH_ALIGNMENT
            || (bytes != desc.Width*8 && !((depth || (fmt == DXGI_FORMAT_R11G11B10_FLOAT || fmt == DXGI_FORMAT_R10G10B10A2_UNORM)) && bytes == desc.Width*4))
            || total < UINT64(rows-1)*f.RowPitch+bytes || total > UINT64(rows)*f.RowPitch) return E_INVALIDARG;
        auto& m = p->info;
        m = {f.Width,f.Height,f.RowPitch,UINT(bytes),UINT(bytes/desc.Width),depth || (fmt == DXGI_FORMAT_R11G11B10_FLOAT || fmt == DXGI_FORMAT_R10G10B10A2_UNORM) ? 1u : 4u,
            desc.Format,fmt,f.Format,proven,depth ? "<f4" : (fmt == DXGI_FORMAT_R11G11B10_FLOAT || fmt == DXGI_FORMAT_R10G10B10A2_UNORM) ? "<u4" : fmt == DXGI_FORMAT_R16G16B16A16_UNORM ? "<u2" : "<f2"};
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC out{};
        out.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        out.Width = UINT64(rows)*m.pitch;
        out.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        out.Height = out.DepthOrArraySize = out.MipLevels = 1;
        out.SampleDesc.Count = 1;
        hr = d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&out,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&p->buffer));
        if (FAILED(hr)) return hr;
        hr = d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&p->fence));
        if (FAILED(hr)) return hr;
        p->source = resource;
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Transition = {resource,0,proven,D3D12_RESOURCE_STATE_COPY_SOURCE};
        D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource = resource;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.SubresourceIndex = 0;
        to.pResource = p->buffer.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = layout;
        job_ = std::move(p);
        cmd->ResourceBarrier(1,&barrier);
        cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        cmd->ResourceBarrier(1,&barrier);
        return S_OK;
    }
    // Only AFTER ExecuteCommandLists has returned on the actual queue.
    // A pre-execute callback cannot signal this fence safely.
    HRESULT submitted(ID3D12CommandQueue* queue) {
        if (!job_ || job_->signalled || !queue) return E_INVALIDARG;
        auto& p = *job_;
        p.submitted = true;
        if (!belongs(p.device.Get(),queue) || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT
            || (p.queue && p.queue.Get() != queue)) return E_INVALIDARG;
        p.queue = queue;
        const auto hr = queue->Signal(p.fence.Get(),1);
        p.signalled = SUCCEEDED(hr);
        return hr;
    }
    HRESULT poll() const {
        if (!job_) return E_UNEXPECTED;
        if (!job_->signalled) return E_PENDING;
        const auto done = job_->fence->GetCompletedValue();
        if (done == UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return done ? S_OK : E_PENDING;
    }
    // File I/O is synchronous. Call off the render path after poll() == S_OK.
    HRESULT save(const wchar_t* base) const {
        if (!base || !*base) return E_INVALIDARG;
        const auto hr = poll();
        if (hr != S_OK) return hr;
        try {
            const std::wstring name(base);
            return dump(*job_,name+L".raw",name+L".json");
        } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }
    HRESULT discardUnsubmitted() {
        if (!job_ || job_->submitted) return E_INVALIDARG;
        job_.reset();
        return S_OK;
    }
    HRESULT retire() {
        const auto hr = poll();
        if (hr == S_OK) job_.reset();
        return hr;
    }
};
} // namespace rcvr::readout
