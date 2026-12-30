#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "readout.hpp"
#include <dxgi1_4.h>
#include <cwchar>

namespace {
template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n", __LINE__); return 1; } } while (false)
#define OK(expr) do { const HRESULT hr_ = (expr); if (hr_ != S_OK) { std::printf("HRESULT %08lx line %d\n", static_cast<unsigned long>(hr_), __LINE__); return 1; } } while (false)
using rcvr::readout::Capture;

int exercise(ID3D12Device* d,ID3D12CommandQueue* queue,const wchar_t* name,DXGI_FORMAT format,
             DXGI_FORMAT view,unsigned width) {
    const bool depth = view == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    const auto state = depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
    Ref<ID3D12CommandAllocator> alloc;
    OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;
    OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = 41;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = depth ? 1 : 2;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Ref<ID3D12Resource> image;
    OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&image)));
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = depth ? D3D12_DESCRIPTOR_HEAP_TYPE_DSV : D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 1;
    Ref<ID3D12DescriptorHeap> views;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views)));
    auto handle = views->GetCPUDescriptorHandleForHeapStart();
    if (depth) {
        D3D12_DEPTH_STENCIL_VIEW_DESC v{};
        v.Format = view;
        v.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d->CreateDepthStencilView(image.Get(),&v,handle);
    } else {
        D3D12_RENDER_TARGET_VIEW_DESC v{};
        v.Format = view;
        v.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        d->CreateRenderTargetView(image.Get(),&v,handle);
    }
    Capture captures[2];
    auto* c = cmd.Get();
    auto* r = image.Get();
    CHECK(captures[0].record(c,r,D3D12_RESOURCE_STATE_COMMON,view) == E_INVALIDARG);
    CHECK(captures[0].record(c,r,state,DXGI_FORMAT_R8G8B8A8_UNORM) == E_INVALIDARG);
    CHECK(captures[0].record(c,r,depth ? D3D12_RESOURCE_STATE_RENDER_TARGET :
          D3D12_RESOURCE_STATE_DEPTH_WRITE,view) == E_INVALIDARG);
    if (format == DXGI_FORMAT_R16G16B16A16_TYPELESS) CHECK(captures[0].record(c,r,state) == E_INVALIDARG);
    // Drop a list before execution. Its target must be reusable afterwards.
    OK(captures[0].record(c,r,state,view));
    OK(c->Close());
    OK(alloc->Reset());
    OK(c->Reset(alloc.Get(),nullptr));
    OK(captures[0].discardUnsubmitted());
    for (unsigned i = 0; i != 2; ++i) {
        const float rgba[4]{i ? .75f : .25f,.5f,i ? .25f : .75f,1.f};
        if (depth) c->ClearDepthStencilView(handle,D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL,
                                            rgba[0],UINT8(0xa0+i),0,nullptr);
        else c->ClearRenderTargetView(handle,rgba,0,nullptr);
        OK(captures[i].record(c,r,state,view));
        CHECK(captures[i].busy() && captures[i].record(c,r,state,view) == E_PENDING);
        CHECK(captures[i].poll() == E_PENDING && captures[i].retire() == E_PENDING);
    }
    OK(c->Close());
    Ref<ID3D12Fence> latch;
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&latch)));
    OK(queue->Wait(latch.Get(),1));
    ID3D12CommandList* lists[]{c};
    queue->ExecuteCommandLists(1,lists);
    image.Reset(); // Captures own the source until their queue fences finish.
    bool blocked = true;
    for (auto& cap : captures) {
        blocked &= cap.submitted(queue) == S_OK && cap.poll() == E_PENDING && cap.retire() == E_PENDING
            && cap.discardUnsubmitted() == E_INVALIDARG && cap.save(name) == E_PENDING;
    }
    OK(latch->Signal(1));
    CHECK(blocked);
    for (unsigned i = 0; i != 2; ++i) {
        auto& cap = captures[i];
        const auto until = GetTickCount64()+4000;
        while (cap.poll() == E_PENDING && GetTickCount64() < until) Sleep(1);
        OK(cap.poll());
        const auto& m = *cap.metadata();
        CHECK(m.width == width && m.height == desc.Height && m.channels == (depth || view == DXGI_FORMAT_R11G11B10_FLOAT ? 1u : 4u)
            && m.rowBytes == width*m.pixelBytes && m.pitch >= m.rowBytes && m.state == state);
        std::wstring path = std::wstring(name) + (i ? L"-1" : L"-0");
        OK(cap.save(path.c_str()));
        CHECK(FAILED(cap.save(path.c_str())));
        std::printf("resource=%u view=%u copy=%u pixel=%u pitch=%u width=%u sample=%u\n",unsigned(m.resourceFormat),
            unsigned(m.viewFormat),unsigned(m.copyFormat),m.pixelBytes,m.pitch,m.width,i);
        OK(cap.retire());
        CHECK(!cap.busy());
    }
    return 0;
}
}

int main() {
    setbuf(stdout,nullptr);
    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId == 0x1414 && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    Ref<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC q{};
    OK(d->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    constexpr auto rgb = DXGI_FORMAT_R11G11B10_FLOAT;
    CHECK(!exercise(d.Get(),queue.Get(),L"packed",rgb,rgb,83));
    constexpr auto fp = DXGI_FORMAT_R16G16B16A16_FLOAT, un = DXGI_FORMAT_R16G16B16A16_UNORM;
    constexpr auto typ = DXGI_FORMAT_R16G16B16A16_TYPELESS, ds = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    CHECK(!exercise(d.Get(),queue.Get(),L"motion",un,un,83));
    CHECK(!exercise(d.Get(),queue.Get(),L"color",fp,fp,96));
    CHECK(!exercise(d.Get(),queue.Get(),L"motion-typ",typ,un,83));
    CHECK(!exercise(d.Get(),queue.Get(),L"color-typ",typ,fp,83));
    CHECK(!exercise(d.Get(),queue.Get(),L"depth",ds,ds,83));
    CHECK(!exercise(d.Get(),queue.Get(),L"depth-typ",DXGI_FORMAT_R32G8X24_TYPELESS,ds,2824));
    return 0;
}
