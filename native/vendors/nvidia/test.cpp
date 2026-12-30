// CPU-only. Link with dlssg.cpp, excluding platform.cpp and the NVIDIA library.
// The real helper header marshals every parameter to this mock C API.
#include "platform.hpp"
#include "api.hpp"
#include <nvsdk_ngx_helpers_dlssg_d3d.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>

#ifdef NDEBUG
#error The isolated CPU mock checks require assertions.
#endif

extern "C" const rcvr::nvidia::ApiV1* __cdecl rcvrDlssgGetApiV1();

namespace {
using namespace rcvr::nvidia;
using Ngx = NVSDK_NGX_Result;
constexpr Ngx success = NVSDK_NGX_Result_Success;
constexpr Ngx failure = NVSDK_NGX_Result_FAIL_FeatureNotSupported;
struct Map {
    std::map<std::string,unsigned> integers;
    std::map<std::string,float> floats;
    std::map<std::string,void*> pointers;
    NVSDK_NGX_Parameter* key() { return reinterpret_cast<NVSDK_NGX_Parameter*>(this); }
    NVSDK_NGX_Handle* handle() { return reinterpret_cast<NVSDK_NGX_Handle*>(this); }
};
Map maps[2], caps;
Map& mapFor(NVSDK_NGX_Parameter* p) {
    assert(p == maps[0].key() || p == maps[1].key());
    return *reinterpret_cast<Map*>(p);
}
unsigned deviceToken, listToken;
auto* device = reinterpret_cast<ID3D12Device*>(&deviceToken);
auto* list = reinterpret_cast<ID3D12GraphicsCommandList*>(&listToken);
bool supported = true, acceptedVersion = true;
int failCreate = -1, failEvaluate = -1;
int initCalls, shutdownCalls, instances, parameters, calls;
struct Resource {
    D3D12_RESOURCE_DESC desc{};
    ID3D12Resource* get() { return reinterpret_cast<ID3D12Resource*>(this); }
    Resource(unsigned w, unsigned h, DXGI_FORMAT fmt, bool output = false) {
        desc.Dimension = h ? D3D12_RESOURCE_DIMENSION_TEXTURE2D : D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = w;
        desc.Height = h;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Format = fmt;
        if (output) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }
};
constexpr auto rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
Resource color(4224, 2376, rgba);
Resource depth(2816, 1584, DXGI_FORMAT_R32_FLOAT);
Resource motion(2816, 1584, DXGI_FORMAT_R16G16_FLOAT);
Resource output[] = {{2112, 2314, rgba, true}, {2112, 2314, rgba, true}};
Resource disable[] = {{4, 0, DXGI_FORMAT_UNKNOWN, true}, {4, 0, DXGI_FORMAT_UNKNOWN, true}};
Pair source(std::uint64_t id) {
    Pair p{};
    for (unsigned i = 0; i != 2; ++i) {
        auto& e = p.eyes[i];
        e.index = i;
        e.frame = id;
        constexpr auto srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr auto uav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        e.color = {color.get(), i*2112, 31, srv};
        e.depth = {depth.get(), i*1408, 21, srv};
        e.motion = {motion.get(), i*1408, 21, srv};
        e.motionToPixels[0] = 1408;
        e.motionToPixels[1] = -1542;
        e.interpolated = {output[i].get(), uav};
        e.disable = {disable[i].get(), uav};
        auto& c = e.camera;
        c.nearPlane = .05f;
        c.farPlane = 1000.f;
        c.fovRadians = 1.7f;
        c.aspect = 2112.f/2314;
        c.position[0] = i ? .032f : -.032f;
        c.up[1] = c.forward[2] = c.right[0] = 1.f;
        c.viewToClip[0][0] = c.viewToClip[1][1] = c.viewToClip[2][3] = 1;
        c.viewToClip[3][2] = c.nearPlane;
        c.clipToView[0][0] = c.clipToView[1][1] = c.clipToView[3][2] = 1;
        c.clipToView[2][3] = 1 / c.nearPlane;
        for (int j = 0; j != 4; ++j) c.clipToPrevious[j][j] = c.previousToClip[j][j] = 1.f;
    }
    return p;
}
}

namespace rcvr::nvidia::detail {
bool compatibleRuntime(const Config&) { return acceptedVersion; }
bool validList(ID3D12Device* d, ID3D12GraphicsCommandList* l) { return d == device && l == list; }
bool describe(ID3D12Device* d, ID3D12Resource* res, D3D12_RESOURCE_DESC& out) {
    if (d != device || !res) return false;
    out = reinterpret_cast<Resource*>(res)->desc;
    return true;
}
}

Ngx NVSDK_CONV NVSDK_NGX_D3D12_Init_with_ProjectID(const char*, NVSDK_NGX_EngineType engine, const char*,
    const wchar_t*, ID3D12Device* d, const NVSDK_NGX_FeatureCommonInfo* info, NVSDK_NGX_Version ver) {
    assert(engine == NVSDK_NGX_ENGINE_TYPE_CUSTOM && d == device && info->PathListInfo.Length == 1);
    assert(ver == NVSDK_NGX_Version_API);
    ++initCalls;
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_GetCapabilityParameters(NVSDK_NGX_Parameter** out) {
    *out = caps.key();
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_Parameter_GetI(NVSDK_NGX_Parameter* p, const char* key, int* out) {
    assert(p == caps.key());
    *out = std::strcmp(key, NVSDK_NGX_Parameter_FrameGeneration_Available) ? int(failure) : int(supported);
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_AllocateParameters(NVSDK_NGX_Parameter** out) {
    assert(parameters < 2);
    maps[parameters] = {};
    *out = maps[parameters++].key();
    return success;
}
void NVSDK_CONV NVSDK_NGX_Parameter_SetUI(NVSDK_NGX_Parameter* p, const char* k, unsigned x) {
    mapFor(p).integers[k] = x;
}
void NVSDK_CONV NVSDK_NGX_Parameter_SetF(NVSDK_NGX_Parameter* p, const char* k, float x) {
    mapFor(p).floats[k] = x;
}
void NVSDK_CONV NVSDK_NGX_Parameter_SetD3d12Resource(NVSDK_NGX_Parameter* p, const char* k, ID3D12Resource* value) {
    mapFor(p).pointers[k] = value;
}
void NVSDK_CONV NVSDK_NGX_Parameter_SetVoidPointer(NVSDK_NGX_Parameter* p, const char* k, void* value) {
    mapFor(p).pointers[k] = value;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_CreateFeature(ID3D12GraphicsCommandList* l, NVSDK_NGX_Feature f,
    NVSDK_NGX_Parameter* p, NVSDK_NGX_Handle** out) {
    assert(l == list && f == NVSDK_NGX_Feature_FrameGeneration && p == maps[instances].key());
    const auto& m = mapFor(p).integers;
    assert(m.at(NVSDK_NGX_Parameter_Width) == 2112 && m.at(NVSDK_NGX_Parameter_Height) == 2314);
    assert(m.at(NVSDK_NGX_DLSSG_Parameter_InternalWidth) == 1408);
    assert(m.at(NVSDK_NGX_DLSSG_Parameter_InternalHeight) == 1542);
    if (instances == failCreate) return failure;
    *out = maps[instances++].handle();
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_EvaluateFeature_C(ID3D12GraphicsCommandList* l, const NVSDK_NGX_Handle* h,
    const NVSDK_NGX_Parameter* p, PFN_NVSDK_NGX_ProgressCallback_C) {
    const int i = calls++ % 2;
    assert(l == list && p == maps[i].key() && h == maps[i].handle());
    auto& m = maps[i];
    assert(m.pointers.at(NVSDK_NGX_DLSSG_Parameter_OutputInterpolated) == output[i].get());
    assert(m.pointers.at(NVSDK_NGX_DLSSG_Parameter_OutputDisableInterpolation) == disable[i].get());
    assert(m.pointers.at(NVSDK_NGX_DLSSG_Parameter_Backbuffer) == color.get());
    assert(m.pointers.at(NVSDK_NGX_DLSSG_Parameter_MVecs) == motion.get());
    assert(m.pointers.at(NVSDK_NGX_DLSSG_Parameter_Depth) == depth.get());
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_InputBackbufferSubrectBaseX) == i*2112u);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_InputBackbufferSubrectBaseY) == 31);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_OutputInterpolatedSubrectBaseX) == 0);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_MVecsSubrectBaseX) == i*1408u);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_DepthSubrectBaseX) == i*1408u);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_DepthInverted) == 1);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_EvalFlags) == NVSDK_NGX_DLSSG_EvalFlags_UpdateOnlyInsideExtents);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_MultiFrameCount) == 1);
    assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_MultiFrameIndex) == 1);
    assert(m.floats.at(NVSDK_NGX_DLSSG_Parameter_CameraPosX) == (i ? .032f : -.032f));
    assert(m.floats.at(NVSDK_NGX_DLSSG_Parameter_MvecScaleY) == -1542);
    if (i) assert(m.integers.at(NVSDK_NGX_DLSSG_Parameter_Reset) ==
        maps[0].integers.at(NVSDK_NGX_DLSSG_Parameter_Reset));
    return i == failEvaluate ? failure : success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_DestroyParameters(NVSDK_NGX_Parameter* p) {
    if (p != caps.key()) --parameters;
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_ReleaseFeature(NVSDK_NGX_Handle*) {
    --instances;
    return success;
}
Ngx NVSDK_CONV NVSDK_NGX_D3D12_Shutdown1(ID3D12Device* d) {
    assert(d == device && instances == 0 && parameters == 0);
    ++shutdownCalls;
    return success;
}

int main() {
    using namespace rcvr::nvidia;
    StereoFg fg;
    GUID id{};
    assert(SUCCEEDED(CoCreateGuid(&id)));
    wchar_t text[40]{};
    assert(StringFromGUID2(id,text,40) == 39);
    char guid[37]{};
    for (int i = 0; i != 36; ++i) guid[i] = char(text[i+1]);
    Config cfg{device, nullptr, "cpu-test", L"", L"", 2112, 2314, 1408, 1542, rgba};
    assert(fg.open(cfg,list).status == Status::invalidConfig);
    cfg.projectGuid = guid;
    acceptedVersion = false;
    assert(fg.open(cfg,list).status == Status::incompatibleSdk && !initCalls);
    acceptedVersion = true;
    assert(fg.open(cfg,nullptr).status == Status::invalidCommandList);
    supported = false;
    assert(fg.open(cfg,list).status == Status::unavailable && !parameters && !instances);
    supported = true;
    failCreate = 1;
    assert(fg.open(cfg,list).status == Status::createFailed);
    assert(fg.record(source(1),list).status == Status::notReady);
    assert(fg.closeAfterGpuIdle().status == Status::ok);
    failCreate = -1;
    assert(fg.open(cfg,list).status == Status::ok && parameters == 2 && instances == 2);
    StereoFg second;
    assert(second.open(cfg,list).status == Status::unavailable);
    assert(fg.record(source(1),list).status == Status::warmup);
    const auto result = fg.record(source(2),list);
    assert(!fg.acceptCompleted(result,1,0,0));
    assert(fg.acceptCompleted(result,2,0,0) && !fg.acceptCompleted(result,2,0,0));
    assert(!maps[0].integers.at(NVSDK_NGX_DLSSG_Parameter_Reset));
    auto cut = source(3);
    cut.eyes[1].cut = true;
    assert(fg.record(cut,list).status == Status::warmup);
    assert(maps[0].integers.at(NVSDK_NGX_DLSSG_Parameter_Reset));
    assert(fg.record(source(5),list).status == Status::warmup);
    assert(fg.record(source(5),list).status == Status::invalidHistory);
    auto bad = source(6);
    bad.eyes[1].frame++;
    assert(fg.record(bad,list).status == Status::invalidHistory);
    const int before = calls;
    auto reject = [&](auto mutate) {
        auto p = source(6);
        mutate(p.eyes[1]);
        assert(fg.record(p,list).status == Status::invalidInput && calls == before);
    };
    reject([](Eye& e){ e.color.x--; });
    reject([](Eye& e){ e.depth.x = 0xffffffff; });
    reject([](Eye& e){ e.motion.resource = nullptr; });
    reject([](Eye& e){ e.motionToPixels[0] = 0; });
    reject([](Eye& e){ e.motion.state = D3D12_RESOURCE_STATE_COMMON; });
    reject([](Eye& e){ e.interpolated.resource = output[0].get(); });
    reject([](Eye& e){ e.disable.resource = disable[0].get(); });
    reject([](Eye& e){ e.camera.viewToClip[0][0] = 0; });
    reject([](Eye& e){ e.camera.clipToPrevious[3][0] += 1; });
    reject([](Eye& e){ e.camera.aspect = std::numeric_limits<float>::quiet_NaN(); });
    reject([](Eye& e){ e.camera.up[0] = 1; });
    motion.desc.Format = DXGI_FORMAT_R16G16_UNORM;
    reject([](Eye&){});
    motion.desc.Format = DXGI_FORMAT_R16G16_FLOAT;
    assert(fg.record(source(6),list).status == Status::warmup);
    fg.reset();
    assert(fg.record(source(7),list).status == Status::warmup);
    const auto left = fg.record(source(8),list);
    const auto queued = fg.record(source(9),list);
    assert(left.status == Status::recorded && queued.status == Status::recorded);
    assert(!fg.acceptCompleted(left,8,1,0) && !fg.acceptCompleted(queued,9,0,0));
    assert(fg.record(source(10),list).status == Status::warmup);
    const auto right = fg.record(source(11),list);
    assert(right.status == Status::recorded && !fg.acceptCompleted(right,11,0,1));
    assert(fg.record(source(12),list).status == Status::warmup);
    failEvaluate = 1;
    const auto failed = fg.record(source(13),list);
    assert(failed.status == Status::evaluateFailed && failed.eye == 1 && !fg.acceptCompleted(failed,13,0,0));
    assert(fg.record(source(14),list).status == Status::notReady);
    assert(fg.closeAfterGpuIdle().status == Status::ok && shutdownCalls == initCalls);
    const auto* api = rcvrDlssgGetApiV1();
    assert(compatible(api));
    auto otherAbi = *api;
    ++otherAbi.pairSize;
    assert(!compatible(&otherAbi));
    StereoFg* owner = nullptr;
    Result status{};
    failEvaluate = -1;
    api->open(&cfg,list,&owner,&status);
    assert(owner && status.status == Status::ok);
    const auto p1 = source(1), p2 = source(2);
    api->record(owner,&p1,list,&status);
    assert(status.status == Status::warmup && !api->acceptCompleted(owner,&status,1,0,0));
    api->record(owner,&p2,list,&status);
    assert(status.status == Status::recorded && api->acceptCompleted(owner,&status,2,0,0));
    api->closeAfterGpuIdle(owner,&status);
    assert(status.status == Status::ok && shutdownCalls == initCalls);
    std::printf("API v1: config=%zu pair=%zu result=%zu\n", sizeof(Config), sizeof(Pair), sizeof(Result));
    std::printf("PASS CPU only: %d init/shutdown cycles, %d mock NGX evaluations, 12 invalid-resource/camera cases\n",initCalls,calls);
}
