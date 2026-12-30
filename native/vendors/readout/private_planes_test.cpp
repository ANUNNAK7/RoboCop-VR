#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_4.h>
#include "private_planes.hpp"
#include "../stage.hpp"
#include <cstdio>
#include <cwchar>
#include <vector>

namespace {
using namespace rcvr;
using namespace rcvr::readout;
template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n", __LINE__); return 1; } } while (false)
#define OK(expr) do { const HRESULT hr_ = (expr); if (hr_ != S_OK) { std::printf("HRESULT %08lx line %d\n", static_cast<unsigned long>(hr_), __LINE__); return 1; } } while (false)
constexpr UINT W = 203, H = 69, EW = 96, EH = 64, right = 105;
constexpr auto depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE, motionState = D3D12_RESOURCE_STATE_RENDER_TARGET;
constexpr auto depthView = DXGI_FORMAT_D32_FLOAT_S8X24_UINT, motionView = DXGI_FORMAT_R16G16B16A16_UNORM;

struct List {
    Ref<ID3D12CommandAllocator> allocator;
    Ref<ID3D12GraphicsCommandList> cmd;
    int init(ID3D12Device* d) {
        OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
        OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&cmd)));
        OK(cmd->Close());
        return 0;
    }
    int begin() {
        OK(allocator->Reset());
        OK(cmd->Reset(allocator.Get(),nullptr));
        return 0;
    }
    int execute(ID3D12CommandQueue* q) {
        OK(cmd->Close());
        ID3D12CommandList* lists[]{cmd.Get()};
        q->ExecuteCommandLists(1,lists);
        return 0;
    }
};
template<class F> bool waitTest(F ready) {
    const auto until = GetTickCount64()+4000;
    do { if (ready()) return true; Sleep(1); } while (GetTickCount64() < until);
    return false;
}
HRESULT make(ID3D12Device* d,Ref<ID3D12Resource>& out,DXGI_FORMAT fmt,D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Width = W; desc.Height = H;
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Format = fmt;
    if (state == depthState) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    if (state == motionState) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (state == planes::src) { desc.Width = EW*2; desc.Height = EH; }
    if (fmt == DXGI_FORMAT_UNKNOWN) {
        // Test-only verification of the *consumer's post-Stage output*.
        // No readback resource is used by the shared plane transport.
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = 4*512;
        desc.Height = 1;
    }
    return d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&out));
}
float value(unsigned frame,unsigned eye) { return float(frame+eye+1)*.0625f; }

void sample(ID3D12GraphicsCommandList* cmd,ID3D12Resource* check,const amd::Pair& p) {
    for (unsigned eye = 0; eye != 2; ++eye) for (unsigned lane = 0; lane != 2; ++lane) {
        const auto& tex = lane ? p.eyes[eye].motion : p.eyes[eye].depth;
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {tex.resource,0,tex.state,planes::src};
        cmd->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{},src{};
        dst.pResource = check;
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint = {(2*eye+lane)*512u,{tex.desc.Format,1,1,1,256}};
        src.pResource = tex.resource;
        D3D12_BOX box{EW-1,EH-1,0,EW,EH,1};
        cmd->CopyTextureRegion(&dst,0,0,0,&src,&box);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        cmd->ResourceBarrier(1,&b);
    }
}
int checkValues(ID3D12Resource* check,unsigned frame) {
    D3D12_RANGE empty{0,0};
    void* memory = nullptr;
    OK(check->Map(0,nullptr,&memory));
    bool correct = true;
    for (unsigned eye = 0; eye != 2; ++eye) {
        auto* base = static_cast<unsigned char*>(memory)+eye*1024;
        auto z = *reinterpret_cast<float*>(base);
        auto* v = reinterpret_cast<float*>(base+512);
        const auto t = value(frame,eye);
        std::printf(" %c(z=%.4f vx=%.4f vy=%.4f)",eye ? 'R' : 'L',z,v[0],v[1]);
        correct &= z == t && std::abs(v[0]-t*4) < .0001f && std::abs(v[1]-(1-t)*8) < .0002f;
    }
    std::puts("");
    check->Unmap(0,&empty);
    CHECK(correct);
    return 0;
}

int prepare(fg::Stage& stage,List& post,ID3D12Device* receiver,ID3D12Resource* color,
            ID3D12Resource* check,const PlaneView& view,uint64_t previous) {
    const auto frame = view.ordinal;
    CHECK(view.depth->GetDesc().Format == DXGI_FORMAT_R32_FLOAT);
    CHECK(view.velocity->GetDesc().Format == motionView && view.state == planes::read);
    CHECK(view.produced->GetCompletedValue() == frame);
    fg::Atlas atlas{};
    atlas.hudless = atlas.verifiedMotion = true;
    atlas.deltaMs = 27.7778f;
    atlas.unitsToMeters = 1;
    atlas.color = amd::Texture::owned(color,receiver,planes::src);
    atlas.depth = amd::Texture::owned(view.depth,receiver,view.state);
    atlas.velocity = amd::Texture::owned(view.velocity,receiver,view.state);
    for (auto& stamp : atlas.stamps) stamp = {1,frame};
    for (unsigned eye = 0; eye != 2; ++eye) {
        atlas.cameraStamp[eye] = {1,frame};
        auto& p = atlas.regions[eye];
        p.x = eye ? right : 0; p.width = EW; p.height = EH;
        p.encoding = fg::Encoding::dense;
        p.scale[0] = 4; p.scale[1] = 8;
        auto& c = atlas.cameras[eye];
        c.fovRadians = 1.5f; c.nearPlane = .1f; c.farPlane = 1000;
    }
    CHECK(!post.begin());
    amd::Pair pair{};
    auto list = amd::List::owned(post.cmd.Get(),receiver);
    OK(stage.record(atlas,list,previous,frame,pair));
    sample(post.cmd.Get(),check,pair);
    return 0;
}

// A D3D12 adapter is a per-process singleton. Reopen the last pair on a real
// second WARP device in a child copy of this exact test executable. No process
// discovery or foreign handles. Only our four synthetic handles are inherited.
int childTest(PrivatePlanes& producer) {
    PlaneHandles local{};
    OK(producer.share(local));
    HANDLE allowed[]{local.depth,local.velocity,local.produced,local.returned};
    for (auto h : allowed) CHECK(SetHandleInformation(h,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT));
    wchar_t exe[4096]{},command[4608]{};
    const auto count = GetModuleFileNameW(nullptr,exe,4096);
    CHECK(count > 0 && count < 4096);
    CHECK(std::swprintf(command,4608,L"\"%ls\" --reader %llx %llx %llx %llx %lx %ld",exe,
        uintptr_t(local.depth),uintptr_t(local.velocity),uintptr_t(local.produced),uintptr_t(local.returned),
        local.adapter.LowPart,local.adapter.HighPart) > 0);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    CHECK(size > 0);
    std::vector<unsigned char> storage(size);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    CHECK(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size));
    CHECK(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowed,
                                    sizeof(allowed),nullptr,nullptr));
    PROCESS_INFORMATION process{};
    BOOL started = CreateProcessW(exe,command,nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
        nullptr,nullptr,&si.StartupInfo,&process);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    local.close();
    CHECK(started);
    CloseHandle(process.hThread);
    const DWORD wait = WaitForSingleObject(process.hProcess,15000);
    DWORD code = 1;
    CHECK(GetExitCodeProcess(process.hProcess,&code));
    CloseHandle(process.hProcess);
    std::printf("second WARP process: wait=%lu exit=%lu\n",wait,code);
    CHECK(wait == WAIT_OBJECT_0 && code == 0);
    CHECK(producer.reusable());
    return 0;
}

// The receiving process starts *before* any D3D12 names exist. Only session
// metadata crosses the command line. No handle values or inherited objects.
struct NamedTest {
    LONG64 token{},generation{};
    int slot{3};
    HANDLE process{};
    static constexpr HRESULT duplicate = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    ~NamedTest() { if (process) CloseHandle(process); }
    HANDLE startup(bool create) const {
        wchar_t key[128]{};
        if (std::swprintf(key,128,L"Local\\RCVR38-test-%lld-%lld-ready",token,generation) <= 0) return nullptr;
        return create ? CreateEventW(nullptr,TRUE,FALSE,key) : OpenEventW(EVENT_MODIFY_STATE,FALSE,key);
    }
    int start(PrivatePlanes& producer,ID3D12Device* d) {
        LARGE_INTEGER stamp{};
        CHECK(QueryPerformanceCounter(&stamp));
        token = (LONG64(GetCurrentProcessId()) << 32) | 0x7abcd123;
        generation = stamp.QuadPart;
        HANDLE ready = startup(true);
        CHECK(ready && GetLastError() != ERROR_ALREADY_EXISTS);
        wchar_t exe[4096]{},command[4608]{};
        const auto count = GetModuleFileNameW(nullptr,exe,4096);
        CHECK(count > 0 && count < 4096);
        const auto id = d->GetAdapterLuid();
        CHECK(std::swprintf(command,4608,L"\"%ls\" --named %lld %lld %d %lx %ld",exe,
            token,generation,slot,id.LowPart,id.HighPart) > 0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        CHECK(CreateProcessW(exe,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        const auto initial = WaitForSingleObject(ready,8000);
        CloseHandle(ready);
        CHECK(initial == WAIT_OBJECT_0);
        CHECK(producer.shareNamed(0,generation,slot) == E_INVALIDARG);
        CHECK(producer.shareNamed(token,0,slot) == E_INVALIDARG);
        CHECK(producer.shareNamed(token,generation,-1) == E_INVALIDARG);
        OK(producer.shareNamed(token,generation,slot));
        CHECK(producer.shareNamed(token,generation,slot) == duplicate);
        PrivatePlanes other;
        OK(other.init(d,W,H));
        CHECK(other.shareNamed(token,generation,slot) == duplicate);
        OK(other.shareNamed(token,generation,slot+1));
        PlaneReader probe;
        OK(probe.openNamed(d,token,generation,slot+1,id,W,H));
        OK(other.retire());
        OK(other.init(d,W,H));
        CHECK(other.shareNamed(token,generation,slot+1) == duplicate);
        OK(probe.retire());
        OK(other.shareNamed(token,generation+1,slot));
        OK(other.retire());
        return 0;
    }
    int receive(PlaneReader& reader,ID3D12Device* d,wchar_t** argv) {
        token = std::wcstoll(argv[2],nullptr,10);
        generation = std::wcstoll(argv[3],nullptr,10);
        slot = int(std::wcstol(argv[4],nullptr,10));
        LUID id{std::wcstoul(argv[5],nullptr,16),std::wcstol(argv[6],nullptr,10)};
        CHECK(reader.openNamed(d,token,generation,slot,id,W,H) == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
        HANDLE ready = startup(false);
        CHECK(ready && SetEvent(ready));
        CloseHandle(ready);
        HRESULT result{};
        CHECK(waitTest([&] {
            result = reader.openNamed(d,token,generation,slot,id,W+1,H);
            return result != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && result != E_PENDING;
        }));
        CHECK(result == E_INVALIDARG);
        CHECK(FAILED(reader.openNamed(d,token+1,generation,slot,id,W,H)));
        CHECK(FAILED(reader.openNamed(d,token,generation+2,slot,id,W,H)));
        CHECK(FAILED(reader.openNamed(d,token,generation,slot+2,id,W,H)));
        OK(reader.openNamed(d,token,generation,slot,id,W,H));
        PlaneReader other;
        CHECK(other.openNamed(d,token,generation,slot,id,W,H) == duplicate);
        return 0;
    }
    int finish() {
        const auto wait = WaitForSingleObject(process,8000);
        DWORD code = 1;
        CHECK(GetExitCodeProcess(process,&code));
        std::printf("named WARP receiver: inherit=FALSE pairs=2 wait=%lu exit=%lu\n",wait,code);
        CHECK(wait == WAIT_OBJECT_0 && code == 0);
        return 0;
    }
};
}

int wmain(int argc,wchar_t** argv) {
    setbuf(stdout,nullptr);
    const bool child = argc == 8 && !std::wcscmp(argv[1],L"--reader");
    const bool namedChild = argc == 7 && !std::wcscmp(argv[1],L"--named");
    CHECK(child || namedChild || argc == 1);
    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId == 0x1414 && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d,receiver;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&receiver)));
    Ref<ID3D12CommandQueue> render,consume;
    D3D12_COMMAND_QUEUE_DESC qd{};
    OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&render)));
    OK(receiver->CreateCommandQueue(&qd,IID_PPV_ARGS(&consume)));
    Ref<ID3D12Fence> gate;
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)));
    List draw[2],post;
    for (auto& list : draw) CHECK(!list.init(d.Get()));
    CHECK(!post.init(receiver.Get()));
    PrivatePlanes producer;
    PlaneReader reader;
    PlaneHandles handles;
    NamedTest names;
    if (child) {
        auto handle = [&](unsigned i) { return reinterpret_cast<HANDLE>(std::wcstoull(argv[i],nullptr,16)); };
        handles = {handle(2),handle(3),handle(4),handle(5),
            {std::wcstoul(argv[6],nullptr,16),std::wcstol(argv[7],nullptr,10)},W,H};
    } else if (namedChild) {
        CHECK(!names.receive(reader,receiver.Get(),argv));
    } else {
        OK(producer.init(d.Get(),W,H));
        OK(producer.share(handles));
    }
    if (!namedChild) {
        ++handles.adapter.LowPart;
        CHECK(reader.open(receiver.Get(),handles) == E_INVALIDARG);
        --handles.adapter.LowPart;
        OK(reader.open(receiver.Get(),handles));
        handles.close();
    }
    fg::Stage stage;
    amd::Config cfg{{EW,EH},{EW,EH},DXGI_FORMAT_R8G8B8A8_UNORM,true,false,false};
    OK(stage.init(receiver.Get(),cfg));
    Ref<ID3D12Resource> color,check;
    OK(make(receiver.Get(),color,cfg.colorFormat,planes::src));
    OK(make(receiver.Get(),check,DXGI_FORMAT_UNKNOWN,planes::dst));
    if (child || namedChild) {
        uint64_t previous = 0;
        for (unsigned frame = child ? 7 : 8; frame <= (child ? 7u : 9u); ++frame) {
            PlaneView imported{};
            HRESULT result{};
            CHECK(waitTest([&] { return (result = reader.acquire(frame,imported)) != E_PENDING; }));
            OK(result);
            CHECK(!prepare(stage,post,receiver.Get(),color.Get(),check.Get(),imported,previous));
            CHECK(!post.execute(consume.Get()));
            OK(reader.submitted(consume.Get()));
            CHECK(waitTest([&] { return reader.idle(); }));
            CHECK(!checkValues(check.Get(),frame));
            previous = frame;
        }
        OK(reader.retire());
        return 0;
    }
    Ref<ID3D12DescriptorHeap> ds,rt;
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.NumDescriptors = 1;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&ds)));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rt)));
    auto depthHandle = ds->GetCPUDescriptorHandleForHeapStart();
    auto motionHandle = rt->GetCPUDescriptorHandleForHeapStart();
    std::printf("Microsoft WARP, two DIRECT queues, same process, device singleton=%d\n",d.Get()==receiver.Get());
    unsigned verified = 0;
    for (unsigned frame = 1; frame <= 9; ++frame) {
        if (frame == 8) CHECK(!names.start(producer,d.Get()));
        const bool sameList = frame == 5;
        const bool cancel = frame == 6;
        const auto depthFormat = frame&1 ? depthView : DXGI_FORMAT_R32G8X24_TYPELESS;
        const auto velocityFormat = frame&2 ? motionView : DXGI_FORMAT_R16G16B16A16_TYPELESS;
        Ref<ID3D12Resource> z,m;
        OK(make(d.Get(),z,depthFormat,depthState));
        OK(make(d.Get(),m,velocityFormat,motionState));
        D3D12_DEPTH_STENCIL_VIEW_DESC zv{};
        zv.Format = depthView; zv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d->CreateDepthStencilView(z.Get(),&zv,depthHandle);
        D3D12_RENDER_TARGET_VIEW_DESC mv{};
        mv.Format = motionView; mv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        d->CreateRenderTargetView(m.Get(),&mv,motionHandle);
        CHECK(producer.reusable() && (frame >= 8 || reader.idle()));
        CHECK(!draw[0].begin());
        if (!sameList) CHECK(!draw[1].begin());
        auto* zcmd = draw[0].cmd.Get();
        auto* mcmd = draw[sameList ? 0 : 1].cmd.Get();
        const auto both = D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL;
        for (unsigned eye = 0; eye != 2; ++eye) {
            const auto v = value(frame,eye);
            const float rgba[]{v,1-v,.125f,.625f};
            const LONG x = eye ? right : 0;
            D3D12_RECT rect{x,0,x+int(EW),EH};
            zcmd->ClearDepthStencilView(depthHandle,both,v,UINT8(70+eye),1,&rect);
            mcmd->ClearRenderTargetView(motionHandle,rgba,1,&rect);
        }
        CHECK(producer.record(zcmd,frame,z.Get(),D3D12_RESOURCE_STATE_DEPTH_READ,depthView)==E_INVALIDARG);
        CHECK(producer.record(mcmd,frame,m.Get(),motionState,DXGI_FORMAT_R16G16B16A16_FLOAT)==E_INVALIDARG);
        if (velocityFormat != motionView)
            CHECK(producer.record(mcmd,frame,m.Get(),motionState)==E_INVALIDARG);
        OK(producer.record(zcmd,frame,z.Get(),depthState,depthView,d.Get(),d.Get()));
        CHECK(producer.record(mcmd,frame+1,m.Get(),motionState,motionView)==E_PENDING);
        OK(producer.record(mcmd,frame,m.Get(),motionState,motionView));
        // Reuse render targets immediately. The exported images must retain
        // their original values, and stencil must not be copied as depth.
        zcmd->ClearDepthStencilView(depthHandle,both,0,0,0,nullptr);
        const float black[4]{};
        mcmd->ClearRenderTargetView(motionHandle,black,0,nullptr);
        unsigned first = sameList || cancel ? 0 : frame%2;
        auto& a = draw[first];
        auto& b = draw[1-first];
        PlaneView view{};
        OK(render->Wait(gate.Get(),frame*2-1));
        CHECK(!a.execute(render.Get()));
        CHECK(producer.submitted(render.Get(),a.cmd.Get()) == (sameList ? S_OK : S_FALSE));
        if (!sameList) {
            if (frame < 8) CHECK(reader.acquire(frame,view)==E_PENDING);
            if (cancel) {
                OK(b.cmd->Close());
                OK(b.allocator->Reset());
                OK(b.cmd->Reset(b.allocator.Get(),nullptr));
                OK(b.cmd->Close());
                OK(producer.discardUnsubmitted(b.cmd.Get()));
            } else {
                CHECK(!b.execute(render.Get()));
                OK(producer.submitted(render.Get(),b.cmd.Get()));
            }
        }
        z.Reset(); m.Reset();
        const bool blocked = !producer.reusable() && producer.poll()==E_PENDING
            && (frame >= 8 || reader.acquire(frame,view)==E_PENDING) && producer.retire()==E_PENDING;
        OK(gate->Signal(frame*2-1));
        CHECK(blocked);
        if (cancel) {
            CHECK(waitTest([&] { return producer.abandon() == S_OK; }));
            CHECK(reader.acquire(frame,view)==E_PENDING && producer.reusable());
            continue;
        }
        CHECK(waitTest([&] { return producer.poll() == S_OK; }));
        if (frame == 7) {
            OK(reader.retire());
            CHECK(!childTest(producer));
            ++verified;
            continue;
        }
        if (frame >= 8) {
            CHECK(waitTest([&] { return producer.reusable(); }));
            if (frame == 9) CHECK(!names.finish());
            ++verified;
            continue;
        }
        OK(reader.acquire(frame,view));
        CHECK(!producer.reusable());
        CHECK(!prepare(stage,post,receiver.Get(),color.Get(),check.Get(),view,frame-1));
        OK(consume->Wait(gate.Get(),frame*2));
        CHECK(!post.execute(consume.Get()));
        OK(reader.submitted(consume.Get()));
        const bool held = !producer.reusable() && producer.retire()==E_PENDING && reader.retire()==E_PENDING;
        OK(gate->Signal(frame*2));
        CHECK(held);
        CHECK(waitTest([&] { return producer.reusable() && reader.idle(); }));
        CHECK(reader.acquire(frame,view)==E_INVALIDARG);
        std::printf("frame=%u z=%u v=%u",frame,unsigned(depthFormat),unsigned(velocityFormat));
        CHECK(!checkValues(check.Get(),frame));
        ++verified;
    }
    OK(reader.retire());
    OK(producer.retire());
    CHECK(FAILED(reader.openNamed(d.Get(),names.token,names.generation,names.slot,d->GetAdapterLuid(),W,H)));
    CHECK(verified == 8);
    std::puts("PASS: 8 shared pairs, 16 Stage eyes, 4 format combinations, cancelled half, named writer/reader exclusivity");
    return 0;
}
