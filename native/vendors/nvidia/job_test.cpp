#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_4.h>
#include "job.hpp"
#include <cstdio>

namespace {
using namespace rcvr;
using namespace rcvr::nvidia;
template<typename T> using Ref = Microsoft::WRL::ComPtr<T>;
#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n", __LINE__); return 1; } } while (false)
#define OK(expr) do { const HRESULT hr_ = (expr); if (hr_ != S_OK) { std::printf("HRESULT %08lx line %d\n", static_cast<unsigned long>(hr_), __LINE__); return 1; } } while (false)
constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr auto src = D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr auto dst = D3D12_RESOURCE_STATE_COPY_DEST;
constexpr unsigned W = 128, H = 96, RW = 96, RH = 64;

// Only this mock stands in for NGX. The D3D12 work, flag writes, readback,
// shared textures, both fences and D3D11 inspection are real Microsoft WARP.
struct Mock {
    ID3D12Device* device{};
    Ref<ID3D12DescriptorHeap> cpu, gpu;
    UINT step{};
    unsigned recorded{}, completed{}, resetCount{};
    bool reset{true}, valid{true};
    HRESULT init(ID3D12Device* d) {
        device = d;
        D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};
        step = d->GetDescriptorHandleIncrementSize(desc.Type);
        auto hr = d->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&cpu));
        if (FAILED(hr)) return hr;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        return d->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&gpu));
    }
    static void __cdecl record(StereoFg* token,const Pair* p,ID3D12GraphicsCommandList* cmd,Result* result) {
        auto& self = *reinterpret_cast<Mock*>(token);
        const auto frame = ++self.recorded;
        bool warmup = self.reset || p->eyes[0].cut || p->eyes[1].cut;
        self.reset = false;
        ID3D12DescriptorHeap* heaps[] = {self.gpu.Get()};
        cmd->SetDescriptorHeaps(1,heaps);
        auto from = self.cpu->GetCPUDescriptorHandleForHeapStart();
        auto to = self.gpu->GetCPUDescriptorHandleForHeapStart();
        auto handle = self.gpu->GetGPUDescriptorHandleForHeapStart();
        self.valid &= p->eyes[0].disable.resource != p->eyes[1].disable.resource;
        for (unsigned i = 0; i != 2; ++i) {
            const auto& e = p->eyes[i];
            auto* flag = e.disable.resource;
            auto* in = e.color.resource;
            auto* out = e.interpolated.resource;
            self.valid &= e.frame == frame && e.index == i && e.disable.state == write && flag->GetDesc().Width == 4
                && e.camera.position[0] == (i ? .032f : -.032f) && e.color.state == read
                && e.depth.state == read && e.depth.resource->GetDesc().Width == RW && e.motion.state == read
                && e.motion.resource->GetDesc().Format == DXGI_FORMAT_R32G32_FLOAT && e.interpolated.state == write;
            // Copy distinct eye images, no synthetic claim about interpolation.
            D3D12_RESOURCE_BARRIER b[2]{};
            b[0].Transition = {in,0,read,src};
            b[1].Transition = {out,0,write,dst};
            cmd->ResourceBarrier(2,b);
            cmd->CopyResource(out,in);
            for (auto& barrier : b) std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
            cmd->ResourceBarrier(2,b);
            // Deliberately omit the right write once after an accepted pair.
            if (!(frame == 8 && i)) {
                D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
                view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                view.Format = DXGI_FORMAT_R32_UINT;
                view.Buffer.NumElements = 1;
                self.device->CreateUnorderedAccessView(flag,nullptr,&view,from);
                self.device->CopyDescriptorsSimple(1,to,from,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                const bool veto = (frame == 3 && !i) || (frame == 6 && i);
                // High bytes deliberately nonzero. The SDK owns only byte 0.
                const UINT values[4]{0xcafe0000u | (veto ? (i ? 2u : 1u) : 0u),0,0,0};
                cmd->ClearUnorderedAccessViewUint(handle,from,flag,values,0,nullptr);
            }
            from.ptr += self.step;
            to.ptr += self.step;
            handle.ptr += self.step;
        }
        *result = {warmup ? Status::warmup : Status::recorded,0,-1,frame};
    }
    static unsigned __cdecl accept(StereoFg* token,const Result* job,uint64_t frame,unsigned left,unsigned right) {
        auto& self = *reinterpret_cast<Mock*>(token);
        ++self.completed;
        self.valid &= frame == self.completed && job->frame == frame && left == (frame == 3 ? 1u : 0u)
            && right == (frame == 6 ? 2u : frame == 8 ? 255u : 0u);
        if (left || right) { self.reset = true; ++self.resetCount; return 0; }
        return job->status == Status::recorded;
    }
};
const ApiV1 mockApi{
    sizeof(Config),sizeof(Pair),sizeof(Result),
    [](const Config*,ID3D12GraphicsCommandList*,StereoFg**,Result*) {},
    Mock::record, Mock::accept,
    [](StereoFg*) {}, [](StereoFg*,Result*) {}
};

int exercise(ID3D12Device* d, ID3D11Device5* host, DXGI_FORMAT rgba) {
    Ref<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC qd{};
    OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
    Ref<ID3D12CommandAllocator> alloc;
    OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;
    OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    Ref<ID3D12Fence> fence, gate;
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)));
    Ref<ID3D11DeviceContext> dx;
    host->GetImmediateContext(&dx);
    Ref<ID3D11Texture2D> check;
    D3D11_TEXTURE2D_DESC inspect{};
    inspect.Width = 2*W;
    inspect.Height = H;
    inspect.Format = rgba;
    inspect.MipLevels = inspect.ArraySize = inspect.SampleDesc.Count = 1;
    inspect.Usage = D3D11_USAGE_STAGING;
    inspect.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    OK(host->CreateTexture2D(&inspect,nullptr,&check));
    amd::Config cfg{{W,H},{RW,RH},rgba,true,false,false};
    fg::Stage stage;
    OK(stage.init(d,cfg));
    fg::PublishedPair bridge;
    OK(bridge.init(d,host,cfg));
    Mock mock;
    OK(mock.init(d));
    StereoJob job;
    auto* token = reinterpret_cast<StereoFg*>(&mock);
    auto wrong = mockApi;
    ++wrong.pairSize;
    CHECK(job.init(d,queue.Get(),fence.Get(),&wrong,token,&bridge) == E_INVALIDARG);
    OK(job.init(d,queue.Get(),fence.Get(),&mockApi,token,&bridge));
    auto list = amd::List::owned(cmd.Get(),d);
    fg::Atlas a{};
    a.hudless = a.verifiedMotion = true;
    a.deltaMs = 27.7778f;
    a.unitsToMeters = 1;
    for (unsigned eye = 0; eye != 2; ++eye) {
        auto& p = a.regions[eye];
        p.x = eye*RW;
        p.width = RW;
        p.height = RH;
        p.encoding = fg::Encoding::dense;
        p.scale[0] = p.scale[1] = 1;
        auto& c = a.cameras[eye];
        c.position[0] = eye ? .032f : -.032f;
        c.right[0] = c.up[1] = c.forward[2] = 1;
        c.nearPlane = .1f;
        c.farPlane = 1000;
        c.fovRadians = 1.5f;
        c.aspect = float(W)/H;
        c.viewToClip[0][0] = c.viewToClip[1][1] = c.viewToClip[2][3] = 1;
        c.viewToClip[3][2] = .1f;
        c.clipToView[0][0] = c.clipToView[1][1] = c.clipToView[3][2] = 1;
        c.clipToView[2][3] = 10;
        for (unsigned k = 0; k != 4; ++k) c.clipToPrevious[k][k] = c.previousToClip[k][k] = 1;
    }
    constexpr unsigned colorBytes = 2*W*H*4, zBytes = 2*RW*RH*4;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = colorBytes+3*zBytes;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Height = desc.MipLevels = desc.DepthOrArraySize = 1;
    desc.SampleDesc.Count = 1;
    Ref<ID3D12Resource> upload, atlas[3];
    OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                                  nullptr,IID_PPV_ARGS(&upload)));
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    amd::Texture* images[]{&a.color,&a.depth,&a.velocity};
    const DXGI_FORMAT formats[]{rgba,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32G32_FLOAT};
    for (unsigned slot = 0; slot != 3; ++slot) {
        desc.Format = formats[slot];
        desc.Width = slot ? 2*RW : 2*W;
        desc.Height = slot ? RH : H;
        auto state = slot ? read : src;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&atlas[slot])));
        *images[slot] = amd::Texture::owned(atlas[slot].Get(),d,state);
    }
    auto pixel = [](unsigned x,unsigned y,unsigned frame) {
        return 0xc3000000u | ((x+1)*17u) | (y<<12) | (frame<<20);
    };
    unsigned accepted = 0, warmups = 0;
    for (unsigned frame = 1; frame <= 11; ++frame) {
        if (frame > 1) {
            OK(alloc->Reset());
            OK(cmd->Reset(alloc.Get(),nullptr));
        }
        for (unsigned j = 0; j != 2000 && !job.reusable(); ++j) Sleep(1);
        CHECK(job.reusable());
        D3D12_RANGE empty{0,0};
        void* data = nullptr;
        OK(upload->Map(0,&empty,&data));
        auto* cpu = static_cast<unsigned*>(data);
        for (unsigned y = 0; y != H; ++y)
            for (unsigned x = 0; x != 2*W; ++x) cpu[2*W*y+x] = pixel(x,y,frame);
        auto* z = reinterpret_cast<float*>(cpu+2*W*H);
        for (unsigned i = 0; i != 2*RW*RH; ++i) z[i] = .5f;
        std::memset(z+2*RW*RH,0,2*zBytes);
        upload->Unmap(0,nullptr);
        for (unsigned slot = 0; slot != 3; ++slot) {
            auto& tex = *images[slot];
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {tex.resource,0,tex.state,dst};
            cmd->ResourceBarrier(1,&barrier);
            D3D12_TEXTURE_COPY_LOCATION image{}, buf{};
            image.pResource = tex.resource;
            buf.pResource = upload.Get();
            buf.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            const unsigned width = unsigned(tex.desc.Width);
            buf.PlacedFootprint = {slot ? colorBytes+(slot-1)*zBytes : 0,
                {tex.desc.Format,width,tex.desc.Height,1,width*(slot == 2 ? 8u : 4u)}};
            cmd->CopyTextureRegion(&image,0,0,0,&buf,nullptr);
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
            cmd->ResourceBarrier(1,&barrier);
        }
        const fg::Stamp tag{17,frame};
        for (auto& s : a.stamps) s = tag;
        for (auto& s : a.cameraStamp) s = tag;
        amd::Pair pair{};
        OK(stage.record(a,list,fence->GetCompletedValue(),frame,pair));
        if (frame == 1) {
            auto stale = a;
            ++stale.cameraStamp[1].generation;
            CHECK(job.record(pair,stale,frame) == E_INVALIDARG);
            CHECK(job.record(pair,a,0) == E_INVALIDARG);
        }
        OK(job.record(pair,a,frame));
        CHECK(!job.reusable() && job.record(pair,a,frame) == E_PENDING);
        bool warm = frame == 1 || frame == 4 || frame == 7 || frame == 9;
        CHECK(job.ticket().status == (warm ? Status::warmup : Status::recorded));
        warmups += warm;
        OK(cmd->Close());
        ID3D12CommandList* lists[]{cmd.Get()};
        if (frame == 1 || frame == 10) OK(queue->Wait(gate.Get(),frame));
        queue->ExecuteCommandLists(1,lists);
        OK(job.submitted());
        ID3D11Texture2D* published = nullptr;
        if (frame == 1 || frame == 10) {
            auto early = job.poll(tag,published,frame != 10);
            OK(gate->Signal(frame));
            CHECK(early == E_PENDING && !published && mock.completed == frame-1);
        }
        CHECK(job.poll({tag.generation+1,frame},published) == E_INVALIDARG);
        HRESULT hr = E_PENDING;
        for (unsigned j = 0; j != 4000 && hr == E_PENDING; ++j) {
            hr = job.poll(tag,published);
            if (hr == E_PENDING) Sleep(1);
        }
        CHECK(mock.completed == frame && mock.valid && fence->GetCompletedValue() == frame);
        if (frame != 2 && frame != 5 && frame != 11) {
            CHECK(hr == S_FALSE && !published && job.finish() == E_INVALIDARG);
            continue;
        }
        CHECK(hr == S_OK && published);
        dx->CopyResource(check.Get(),published);
        OK(job.finish());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        OK(dx->Map(check.Get(),0,D3D11_MAP_READ,0,&mapped));
        for (unsigned y = 0; y != H; ++y) {
            auto* row = static_cast<unsigned char*>(mapped.pData)+mapped.RowPitch*y;
            for (unsigned x = 0; x != 2*W; ++x)
                CHECK(reinterpret_cast<unsigned*>(row)[x] == pixel(x,y,frame));
        }
        dx->Unmap(check.Get(),0);
        ++accepted;
    }
    CHECK(mock.resetCount == 3 && accepted == 3 && warmups == 4 && job.reusable());
    std::printf("PASS Microsoft WARP %u-bit mock ApiV1: 11 pairs, 4 warmups, left/right veto, missing flag, "
        "1 dropped, 3 exact D3D11 pairs, no NGX\n",rgba == DXGI_FORMAT_R8G8B8A8_UNORM ? 8u : 10u);
    return 0;
}
}

int main() {
    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId == 0x1414 && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d12;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d12)));
    Ref<ID3D11Device> d11;
    OK(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &d11,nullptr,nullptr));
    Ref<ID3D11Device5> host;
    OK(d11.As(&host));
    CHECK(exercise(d12.Get(),host.Get(),DXGI_FORMAT_R8G8B8A8_UNORM) == 0);
    CHECK(exercise(d12.Get(),host.Get(),DXGI_FORMAT_R10G10B10A2_UNORM) == 0);
    return 0;
}
