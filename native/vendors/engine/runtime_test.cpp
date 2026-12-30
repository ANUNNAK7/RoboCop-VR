#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "runtime.hpp"
#include "../xr_route.hpp"
#include "../readout/private_planes.hpp"
#include <cstdio>

namespace {
using namespace rcvr;
using namespace rcvr::fg;
using namespace rcvr::fg::engine;
template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n", __LINE__); return 1; } } while (false)
#define OK(expr) do { const HRESULT hr_ = (expr); if (hr_ != S_OK) { std::printf("HRESULT %08lx line %d\n", static_cast<unsigned long>(hr_), __LINE__); return 1; } } while (false)
#ifdef RCVR_REPLAY_HD
constexpr unsigned W = 1280, H = 720;
#else
constexpr unsigned W = 384, H = 256;
#endif
constexpr unsigned P = 2*W*H, bytes = P*4;
constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr auto src = D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr auto dst = D3D12_RESOURCE_STATE_COPY_DEST;

HRESULT buffer(ID3D12Device* d,unsigned size,Ref<ID3D12Resource>& output) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Height = desc.MipLevels = desc.DepthOrArraySize = 1;
    desc.SampleDesc.Count = 1;
    return d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
        nullptr,IID_PPV_ARGS(output.GetAddressOf()));
}
template<class F> bool waitTest(F ready) {
    const auto until = GetTickCount64()+10000;
    do { if (ready()) return true; Sleep(1); } while (GetTickCount64() < until);
    return false;
}

// The DLL linked to NGX is deliberately absent. This mock runs the NVIDIA
// command path on WARP and verifies that Options strings survive the caller.
struct Mock {
    Ref<ID3D12Resource> flags;
    const char* version{};
    bool reset{true}, valid{true};
    unsigned opens{}, closes{}, checks{}, rejected{};
    unsigned failAt{};
    static Mock& get() { static Mock mock; return mock; }
    static void __cdecl open(const nvidia::Config* cfg,ID3D12GraphicsCommandList*,nvidia::StereoFg** token,nvidia::Result* r) {
        auto& self = get();
        self.version = cfg->hostVersion;
        self.reset = true;
        self.valid &= cfg->width == W && cfg->renderWidth == W && cfg->height == H && cfg->renderHeight == H && cfg->reversedZ;
        self.valid &= SUCCEEDED(buffer(cfg->device,8,self.flags));
        if (!self.valid) return;
        D3D12_RANGE empty{0,0};
        void* data = nullptr;
        if (FAILED(self.flags->Map(0,&empty,&data))) return;
        const unsigned values[]{0,1};
        std::memcpy(data,values,sizeof(values));
        self.flags->Unmap(0,nullptr);
        ++self.opens;
        *token = reinterpret_cast<nvidia::StereoFg*>(&self);
        *r = {nvidia::Status::ok};
    }
    static void __cdecl record(nvidia::StereoFg* token,const nvidia::Pair* pair,ID3D12GraphicsCommandList* cmd,nvidia::Result* r) {
        auto& self = *reinterpret_cast<Mock*>(token);
        self.valid &= std::strcmp(self.version,"cpu-only") == 0;
        const auto frame = pair->eyes[0].frame;
        if (frame == self.failAt) { *r = {nvidia::Status::evaluateFailed,1,1,frame}; return; }
        bool warm = self.reset;
        for (auto& e : pair->eyes) {
            warm |= e.cut;
            D3D12_RESOURCE_BARRIER b[3]{};
            b[0].Transition = {e.color.resource,0,read,src};
            b[1].Transition = {e.interpolated.resource,0,write,dst};
            b[2].Transition = {e.disable.resource,0,write,dst};
            cmd->ResourceBarrier(3,b);
            cmd->CopyResource(e.interpolated.resource,e.color.resource);
            cmd->CopyBufferRegion(e.disable.resource,0,self.flags.Get(),(frame == 4 && e.index) ? 4 : 0,4);
            for (auto& v : b) std::swap(v.Transition.StateBefore,v.Transition.StateAfter);
            cmd->ResourceBarrier(3,b);
        }
        self.reset = false;
        *r = {warm ? nvidia::Status::warmup : nvidia::Status::recorded,0,-1,frame};
    }
    static unsigned __cdecl complete(nvidia::StereoFg* token,const nvidia::Result* r,uint64_t frame,unsigned l,unsigned right) {
        auto& self = *reinterpret_cast<Mock*>(token);
        ++self.checks;
        self.valid &= r->frame == frame && !l && right == unsigned(frame == 4);
        if (right || l) { ++self.rejected; self.reset = true; return 0; }
        return r->status == nvidia::Status::recorded;
    }
    static void __cdecl close(nvidia::StereoFg* token,nvidia::Result* r) {
        auto& self = *reinterpret_cast<Mock*>(token);
        ++self.closes;
        self.flags.Reset();
        *r = {nvidia::Status::ok};
    }
};
const nvidia::ApiV1 fake{sizeof(nvidia::Config),sizeof(nvidia::Pair),sizeof(nvidia::Result),
    Mock::open,Mock::record,Mock::complete,[](nvidia::StereoFg*) { Mock::get().reset = true; },Mock::close};

struct Producer {
    Ref<ID3D12Device> d;
    Ref<ID3D12CommandQueue> queue;
    Ref<ID3D12CommandAllocator> alloc;
    Ref<ID3D12GraphicsCommandList> cmd;
    Ref<ID3D12Fence> fence;
    Ref<ID3D12Resource> upload, atlas[3];
    Atlas inputs{};
    int init(ID3D12Device* device) {
        d = device;
        D3D12_COMMAND_QUEUE_DESC q{};
        OK(d->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
        OK(d->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&alloc)));
        OK(d->CreateCommandList(0,q.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
        OK(cmd->Close());
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
        OK(buffer(d.Get(),bytes*4,upload));
        inputs.hudless = inputs.verifiedMotion = true;
        inputs.deltaMs = 27.7778f;
        inputs.unitsToMeters = 1;
        for (unsigned eye = 0; eye != 2; ++eye) {
            auto& p = inputs.regions[eye];
            p.x = eye*W;
            p.width = W;
            p.height = H;
            p.encoding = Encoding::dense;
            p.scale[0] = p.scale[1] = 1;
            auto& c = inputs.cameras[eye];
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
        return 0;
    }
    int prepare(unsigned frame,DXGI_FORMAT fmt,readout::PrivatePlanes* publish=nullptr,const void* capture=nullptr) {
        OK(alloc->Reset());
        OK(cmd->Reset(alloc.Get(),nullptr));
        void* data = nullptr;
        D3D12_RANGE empty{0,0};
        OK(upload->Map(0,&empty,&data));
        auto* cpu = static_cast<unsigned*>(data);
        auto* z = reinterpret_cast<float*>(cpu+P);
        auto* mv = z+P;
        for (unsigned eye = 0; eye != 2; ++eye) {
            unsigned left = eye ? W-128-frame*12 : 64+frame*12;
            for (unsigned y = 0; y != H; ++y) for (unsigned x = 0; x != W; ++x) {
                const unsigned at = y*W*2+x+eye*W;
                bool object = x >= left && x < left+64 && y >= 48 && y < 208;
                unsigned c = object ? (eye ? 0xff20f020u : 0xff2020f0u)
                    : 0xff101010u+((((x^y)>>4)&1u)*0x080808u);
                if (fmt == DXGI_FORMAT_R10G10B10A2_UNORM)
                    c = 0xc0000000u | ((c&255u)<<2) | (((c>>8)&255u)<<12) | (((c>>16)&255u)<<22);
                cpu[at] = c;
                z[at] = object ? .85f : .2f;
                if(publish){
                    // Same object trajectory, packed as the linear UE hypothesis.
                    auto packed=reinterpret_cast<uint16_t*>(mv)+4*at;
                    packed[0]=object?uint16_t(std::lround(32767.+(eye?-24.:24.)/W*.2495*65535.)):0;
                    packed[1]=object?32767:0;
                    packed[2]=packed[3]=0;
                }else{
                    mv[at*2] = object ? (eye ? 12.f : -12.f) : 0.f;
                    mv[at*2+1] = 0.f;
                }
            }
        }
        // Only the offline replay harness supplies a packed capture.
        if(capture){
            CHECK(publish&&fmt==DXGI_FORMAT_R8G8B8A8_UNORM);
            std::memcpy(data,capture,bytes*4);
        }
        upload->Unmap(0,nullptr);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = W*2;
        desc.Height = H;
        desc.MipLevels = desc.DepthOrArraySize = 1;
        desc.SampleDesc.Count = 1;
        amd::Texture* set[]{&inputs.color,&inputs.depth,&inputs.velocity};
        DXGI_FORMAT formats[]{fmt,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32G32_FLOAT};
        if(publish){formats[1]=DXGI_FORMAT_R32G8X24_TYPELESS;formats[2]=DXGI_FORMAT_R16G16B16A16_UNORM;}
        for (unsigned slot = 0; slot != 3; ++slot) {
            desc.Format = formats[slot];
            if(publish&&slot)desc.Flags=slot==1?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,dst,nullptr,IID_PPV_ARGS(&atlas[slot])));
            auto state = slot ? read : src;
            if(publish&&slot)state=slot==1?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET;
            *set[slot] = amd::Texture::owned(atlas[slot].Get(),d.Get(),state);
            D3D12_TEXTURE_COPY_LOCATION texture{}, buf{};
            texture.pResource = atlas[slot].Get();
            buf.pResource = upload.Get();
            buf.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            buf.PlacedFootprint = {bytes*slot,{formats[slot],2*W,H,1,W*(slot == 2 ? 16u : 8u)}};
            if(publish&&slot==1){
                UINT rows{}; UINT64 rowSize{};
                d->GetCopyableFootprints(&desc,0,1,bytes*slot,&buf.PlacedFootprint,&rows,&rowSize,nullptr);
                CHECK(rowSize==W*8&&buf.PlacedFootprint.Footprint.RowPitch==rowSize&&rows==H);
            }
            cmd->CopyTextureRegion(&texture,0,0,0,&buf,nullptr);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {texture.pResource,0,dst,state};
            cmd->ResourceBarrier(1,&barrier);
            if(publish&&slot)OK(publish->record(cmd.Get(),frame,texture.pResource,state));
        }
        for (auto& stamp : inputs.stamps) stamp = {17,frame};
        for (auto& stamp : inputs.cameraStamp) stamp = {17,frame};
        inputs.cut = frame == 8;
        OK(cmd->Close());
        ID3D12CommandList* lists[]{cmd.Get()};
        queue->ExecuteCommandLists(1,lists);
        if(publish)OK(publish->submitted(queue.Get(),cmd.Get()));
        OK(queue->Signal(fence.Get(),frame));
        CHECK(waitTest([&] { return fence->GetCompletedValue() == frame; }));
        return 0;
    }
    void release() {
        for (auto& t : atlas) t.Reset();
        inputs.color = inputs.depth = inputs.velocity = {};
    }
};

int checkStereo(ID3D11DeviceContext* dx,ID3D11Texture2D* staging,unsigned frame,bool nv,bool ten) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    OK(dx->Map(staging,0,D3D11_MAP_READ,0,&mapped));
    bool valid = true;
    for (unsigned eye = 0; eye != 2; ++eye) {
        unsigned count = 0, sum = 0, wrong = 0;
        for (unsigned y = 80; y < 176; ++y) {
            auto* row = reinterpret_cast<unsigned*>(static_cast<unsigned char*>(mapped.pData)+mapped.RowPitch*y);
            for (unsigned x = 0; x < W; ++x) {
                unsigned pixel = row[eye*W+x];
                unsigned offset = ten ? 2 : 0, shift = ten ? 10 : 8;
                if (((pixel>>(offset+shift*eye))&255u) > 120) { ++count; sum += x; }
                if (((pixel>>(offset+shift*(1-eye)))&255u) > 120) ++wrong;
            }
        }
        float center = count ? float(sum)/count : -1;
        float target = (eye ? W-128-frame*12 : 64+frame*12)+31.5f+(nv ? 0 : (eye ? 6.f : -6.f));
        valid &= count > 5000 && count < 7300 && !wrong && std::abs(center-target) < 3.f;
    }
    dx->Unmap(staging,0);
    CHECK(valid);
    return 0;
}

// Synthetic XR handles only. We exercise the exact D3D11 copy, composition
// layout, pose and timing policy without creating or touching an XR session.
int exerciseRoute(Options opts,const wchar_t* provider,ID3D11Texture2D* staging) {
    const bool nv = opts.provider == Provider::nvidia;
    const bool ten = opts.config.colorFormat == DXGI_FORMAT_R10G10B10A2_UNORM;
    Producer producer;
    CHECK(!producer.init(opts.device));
    Ref<ID3D11DeviceContext> dx;
    opts.receiver->GetImmediateContext(&dx);
    Ref<ID3D11Texture2D> swapImage;
    D3D11_TEXTURE2D_DESC desc{};
    staging->GetDesc(&desc);
    desc.CPUAccessFlags = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    OK(opts.receiver->CreateTexture2D(&desc,nullptr,&swapImage));
    if (!nv) {
        opts.module = LoadLibraryExW(provider,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(opts.module);
    }
    Runtime runtime;
    OK(runtime.init(opts));
    if (opts.module) CHECK(FreeLibrary(opts.module));
    XrRoute route;
    route.attach(&runtime);
    constexpr XrDuration period = 13888889;
    constexpr XrTime start = 5000000000ll;
    const auto normalHandle = reinterpret_cast<XrSwapchain>(staging);
    const auto generatedHandle = reinterpret_cast<XrSwapchain>(swapImage.Get());
    XrCompositionLayerProjection normal{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView views[2]{};
    normal.views = views;
    normal.viewCount = 2;
    normal.space = reinterpret_cast<XrSpace>(opts.receiver);
    unsigned generated = 0, calls = 0, endpoints = 0;
    for (unsigned frame = 1; frame <= 9; ++frame) {
        CHECK(waitTest([&] { return runtime.ready(); }));
        CHECK(!producer.prepare(frame,opts.config.colorFormat));
        auto& a = producer.inputs;
        const auto tag = a.stamps[0];
        // Frame 3 arrives a full tick early, replacing the held real frame 2.
        const XrTime sample = start + (frame*2-(frame >= 3))*period;
        const XrTime tick = sample + 2*period;
        const auto pose = uint64_t(1000+(sample-start)/period);
        for (unsigned i = 0; i != 2; ++i) {
            auto& view = views[i];
            view.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            view.subImage = {normalHandle,{{int(i*W),3},{int(W),int(H)-6}},0};
            view.fov = {-.9f+.08f*i,.82f+.08f*i,.76f,-.74f};
            view.pose.position = {(i ? .032f : -.032f)+frame*.002f,1.7f,-float(frame)*.006f};
            const float sign = frame%2 ? 1.f : -1.f;
            view.pose.orientation = {0,sign*std::sin(frame*.004f),0,sign*std::cos(frame*.004f)};
        }
        OK(runtime.submit(a,producer.fence.Get(),frame));
        CHECK(route.available() && route.track(tag.generation,tag.source,pose,sample,a.cut));
        CHECK(!route.available());
        producer.release();
        HRESULT ready = E_PENDING;
        CHECK(waitTest([&] { ready = route.pollReady(); return ready != E_PENDING; }));
        const bool suppressed = frame == 1 || frame == 8 || (nv && (frame == 4 || frame == 5));
        CHECK(ready == (suppressed ? S_FALSE : S_OK));
        CHECK(route.pollReady() == ready);
        const auto before = calls;
        auto copy = [&](ID3D11Texture2D* published) -> XrSwapchain {
            ++calls;
            // A failed copy must retain the real projection, not its midpoint pose.
            if (!published || frame == 7) return nullptr;
            dx->CopyResource(swapImage.Get(),published);
            dx->CopyResource(staging,swapImage.Get());
            return generatedHandle;
        };
        auto* shown = route.tick(tick,period,tag.generation,pose,sample,&normal,true,true,copy);
        const bool attempt = !suppressed && frame != 3;
        CHECK(route.available() && calls == before+unsigned(attempt));
        if (!attempt || frame == 7) {
            CHECK(shown == &normal && shown->views[0].subImage.swapchain == normalHandle);
            continue;
        }
        CHECK(shown && shown != &normal && shown->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        CHECK(shown->space == normal.space && shown->viewCount == 2 && shown->views && shown->views != views);
        const float midpoint = float(frame)-.5f;
        for (unsigned i = 0; i != 2; ++i) {
            const auto& v = shown->views[i];
            CHECK(v.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW && !v.next);
            CHECK(v.subImage.swapchain == generatedHandle && v.subImage.imageArrayIndex == 0);
            const auto& rect = v.subImage.imageRect;
            CHECK(rect.offset.x == int(i*W) && rect.offset.y == 3 && rect.extent.width == int(W)
                && rect.extent.height == int(H)-6);
            CHECK(!std::memcmp(&v.fov,&views[i].fov,sizeof(v.fov)));
            CHECK(views[i].subImage.swapchain == normalHandle && views[i].pose.position.x ==
                (i ? .032f : -.032f)+frame*.002f);
            const auto& p = v.pose.position;
            CHECK(std::abs(p.x-((i ? .032f : -.032f)+midpoint*.002f)) < .000001f &&
                std::abs(p.y-1.7f) < .000001f && std::abs(p.z+midpoint*.006f) < .000001f);
            const auto& q = v.pose.orientation;
            const float sign = q.w < 0 ? -1.f : 1.f;
            CHECK(std::abs(q.y-sign*std::sin(midpoint*.004f)) < .000001f &&
                std::abs(q.w-sign*std::cos(midpoint*.004f)) < .000001f);
        }
        CHECK(!checkStereo(dx.Get(),staging,frame,nv,ten));
        ++generated;
        if (frame != 2) {
            auto* real = route.tick(tick+period,period,tag.generation,pose,sample,&normal,false,true,copy);
            CHECK(real == &normal && calls == before+1);
            ++endpoints;
        }
    }
    CHECK(generated == (nv ? 3u : 5u) && calls == generated+1 && endpoints+1 == generated);
    route.attach(nullptr);
    CHECK(waitTest([&] { return runtime.shutdown() != E_PENDING; }));
    OK(runtime.shutdown());
    if (nv) {
        auto& m = Mock::get();
        CHECK(m.valid && m.opens == m.closes && m.checks == 9 && m.rejected == 1);
        m = {};
    }
    std::printf("PASS XrRoute fixture: %u stereo copies with content, crop and midpoint poses, "
        "fresh real priority, failed-copy fallback, %u endpoints\n",generated,endpoints);
    return 0;
}

int exercise(ID3D12Device* d,ID3D11Device5* receiver,LUID luid,DXGI_FORMAT fmt,const wchar_t* provider) {
    const bool nv = !provider;
    const bool ten = fmt == DXGI_FORMAT_R10G10B10A2_UNORM;
    std::printf("%s %u-bit\n",nv ? "Mock NVIDIA" : "AMD FI",ten ? 10u : 8u);
    Producer producer;
    CHECK(!producer.init(d));
    Ref<ID3D11Texture2D> check;
    Ref<ID3D11DeviceContext> dx;
    receiver->GetImmediateContext(&dx);
    D3D11_TEXTURE2D_DESC inspect{};
    inspect.Width = 2*W;
    inspect.Height = H;
    inspect.Format = fmt;
    inspect.MipLevels = inspect.ArraySize = inspect.SampleDesc.Count = 1;
    inspect.Usage = D3D11_USAGE_STAGING;
    inspect.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    OK(receiver->CreateTexture2D(&inspect,nullptr,&check));
    Runtime runtime;
    char version[]{"cpu-only"};
    Options opts{};
    opts.provider = nv ? Provider::nvidia : Provider::amd;
    opts.config = {{W,H},{W,H},fmt,true,false,false};
    opts.adapter = luid;
    opts.device = d;
    opts.receiver = receiver;
    if (nv) {
        opts.nvidiaApi = &fake;
        opts.nvidiaConfig = {d,"mock",version,L"",L""};
    } else {
        opts.module = LoadLibraryExW(provider,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(opts.module);
    }
    opts.adapter.LowPart ^= 1;
    CHECK(runtime.init(opts) == E_INVALIDARG);
    opts.adapter = luid;
    OK(runtime.init(opts));
    if (opts.module) { CHECK(FreeLibrary(opts.module)); opts.module = nullptr; }
    version[0] = 'x';
    unsigned passed = 0, rejected = 0;
    for (unsigned frame = 1; frame <= 9; ++frame) {
        CHECK(waitTest([&] { return runtime.ready(); }));
        CHECK(!producer.prepare(frame,fmt));
        const auto& a = producer.inputs;
        const auto tag = a.stamps[0];
        CHECK(runtime.submit(a,producer.fence.Get(),frame+1) == E_PENDING);
        if (frame == 1) {
            auto bad = a;
            ++bad.cameraStamp[1].generation;
            CHECK(runtime.submit(bad) == E_INVALIDARG);
        }
        OK(runtime.submit(a,producer.fence.Get(),frame));
        CHECK(runtime.submit(a) == E_PENDING);
        // The producer no longer owns ANY source image while the GPU is busy.
        producer.release();
        ID3D11Texture2D* published = nullptr;
        CHECK(runtime.poll({18,frame},published) == E_INVALIDARG);
        HRESULT hr = E_PENDING;
        CHECK(waitTest([&] { hr = runtime.poll(tag,published,frame != 7); return hr != E_PENDING; }));
        if (frame == 1 || frame == 7 || frame == 8 || (nv && (frame == 4 || frame == 5))) {
            CHECK(hr == S_FALSE && !published);
            ++rejected;
            continue;
        }
        CHECK(hr == S_OK && published && !runtime.ready());
        if (frame == 9) CHECK(runtime.shutdown() == E_PENDING);
        dx->CopyResource(check.Get(),published);
        OK(runtime.finish());
        CHECK(runtime.finish() == E_INVALIDARG);
        CHECK(!checkStereo(dx.Get(),check.Get(),frame,nv,ten));
        ++passed;
    }
    CHECK(waitTest([&] { return runtime.shutdown() != E_PENDING; }));
    OK(runtime.shutdown());
    CHECK(passed == (nv ? 4u : 6u) && passed+rejected == 9);
    if (nv) {
        auto& m = Mock::get();
        CHECK(m.valid && m.opens == m.closes && m.checks == 9 && m.rejected == 1);
        version[0] = 'c';
        // Unclaimed GPU work and unsubmitted provider failure are separate
        // retirement paths. Neither may double-close or leak a mock owner.
        for (unsigned pass = 0; pass != 3; ++pass) {
            OK(runtime.init(opts));
            if (pass) {
                CHECK(waitTest([&] { return runtime.ready(); }));
                CHECK(!producer.prepare(9+pass,fmt));
                m.failAt = pass == 2 ? 11 : 0;
                const auto hr = runtime.submit(producer.inputs);
                producer.release();
                CHECK(hr == (pass == 2 ? E_FAIL : S_OK));
            }
            CHECK(waitTest([&] { return runtime.shutdown() != E_PENDING; }));
            OK(runtime.shutdown());
            CHECK(m.opens == m.closes && m.valid);
        }
        m = {};
    }
    std::printf("PASS: %u %s pairs with verified left/right image centers, %u skipped\n",passed,
                nv ? "mock" : "interpolated",rejected);
    return exerciseRoute(opts,provider,check.Get());
}
}

int wmain(int argc,wchar_t** argv) {
    setbuf(stdout,nullptr);
    CHECK(argc == 2);
    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId == 0x1414 && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    Ref<ID3D11Device> d11;
    OK(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &d11,nullptr,nullptr));
    Ref<ID3D11Device5> host;
    OK(d11.As(&host));
    std::puts("Microsoft WARP only, no NGX");
    for (auto fmt : {DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM}) {
        CHECK(!exercise(d.Get(),host.Get(),desc.AdapterLuid,fmt,nullptr));
        CHECK(!exercise(d.Get(),host.Get(),desc.AdapterLuid,fmt,argv[1]));
    }
    return 0;
}
