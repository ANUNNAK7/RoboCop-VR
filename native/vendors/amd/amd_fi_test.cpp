#include "amd_fi.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

// This fixture never calls Direct3D, loads AMD code or creates COM objects.
// Each opaque token is an address with stable lifetime, inspected for identity only.
using namespace rcvr::amd;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#test); std::exit(1); } } while (0)
namespace {
int tokens[16]{};
auto* const device = reinterpret_cast<ID3D12Device*>(&tokens[0]);
auto* const commands = reinterpret_cast<ID3D12GraphicsCommandList*>(&tokens[1]);
const Config config{{2048,2048}, {1600,1600}, DXGI_FORMAT_R8G8B8A8_UNORM, true, true, false};

struct Mock {
    int creates{}, destroys{}, calls{}, failCall{}, failCreate{}, failDestroy{};
    bool unsupported{}, overflow{}, failQuery{}, expectReset{true};
    int handles[2]{};
    const Pair* expected{};
} mock;

ffxReturnCode_t query(ffxContext* ctx, ffxQueryDescHeader* h) {
    CHECK(!ctx && h->type == FFX_API_QUERY_DESC_TYPE_GET_VERSIONS);
    auto& q = *reinterpret_cast<ffxQueryDescGetVersions*>(h);
    CHECK(q.device == device && q.createDescType == FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION);
    CHECK(q.outputCount && *q.outputCount >= 2 && q.versionIds);
    q.versionIds[0] = 123;
    q.versionIds[1] = mock.unsupported ? 987 : 0xF600000000401002ull;
    *q.outputCount = mock.overflow ? 17 : 2;
    return mock.failQuery ? FFX_API_RETURN_ERROR : FFX_API_RETURN_OK;
}
ffxReturnCode_t create(ffxContext* ctx, ffxCreateContextDescHeader* h, const ffxAllocationCallbacks* mem) {
    CHECK(!mem && ctx && !*ctx && h->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION);
    const auto& c = *reinterpret_cast<ffxCreateContextDescFrameGeneration*>(h);
    CHECK(c.displaySize.width == 2048 && c.maxRenderSize.width == 1600);
    CHECK(c.flags == (FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE));
    CHECK(c.backBufferFormat == FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM);
    CHECK(h->pNext && h->pNext->type == FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12);
    CHECK(reinterpret_cast<ffxCreateBackendDX12Desc*>(h->pNext)->device == device);
    auto* v = reinterpret_cast<ffxOverrideVersion*>(h->pNext->pNext);
    CHECK(v && v->header.type == FFX_API_DESC_TYPE_OVERRIDE_VERSION && v->versionId == fiProvider);
    CHECK(!v->header.pNext && mock.creates < 2);
    ++mock.creates;
    if (mock.failCreate == mock.creates) return FFX_API_RETURN_ERROR_MEMORY;
    *ctx = &mock.handles[mock.creates-1];
    return 0;
}
ffxReturnCode_t destroy(ffxContext* ctx, const ffxAllocationCallbacks* mem) {
    CHECK(ctx && !mem && (*ctx == &mock.handles[0] || *ctx == &mock.handles[1]));
    if (++mock.destroys == mock.failDestroy) return FFX_API_RETURN_ERROR_RUNTIME_ERROR;
    *ctx = nullptr;
    return 0;
}
const Eye& next(ffxContext* ctx, int phase) {
    const int call = mock.calls++ % 6;
    CHECK(call/2 == phase && ctx && *ctx == &mock.handles[call%2] && mock.expected);
    return mock.expected->eyes[call%2];
}
ffxReturnCode_t configure(ffxContext* ctx, const ffxConfigureDescHeader* h) {
    const Eye& e = next(ctx,0);
    CHECK(h->type == FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION);
    const auto& c = *reinterpret_cast<const ffxConfigureDescFrameGeneration*>(h);
    CHECK(c.flags == FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY);
    CHECK(!c.swapChain && !c.presentCallback && !c.frameGenerationCallback);
    CHECK(c.frameGenerationEnabled && !c.allowAsyncWorkloads && c.frameID == e.frame);
    CHECK(c.generationRect.width == 2048 && c.generationRect.height == 2048);
    return mock.failCall == mock.calls ? FFX_API_RETURN_ERROR_RUNTIME_ERROR : 0;
}
ffxReturnCode_t dispatch(ffxContext* ctx, const ffxDispatchDescHeader* h) {
    if (h->type == FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE) {
        const Eye& e = next(ctx,1);
        const auto& p = *reinterpret_cast<const ffxDispatchDescFrameGenerationPrepare*>(h);
        CHECK(p.frameID == e.frame && p.commandList == commands && p.renderSize.height == 1600);
        CHECK(p.depth.resource == e.depth.resource && p.motionVectors.resource == e.motion.resource);
        CHECK(p.depth.description.format == FFX_API_SURFACE_FORMAT_R32_FLOAT);
        CHECK(p.motionVectors.description.format == FFX_API_SURFACE_FORMAT_R16G16_FLOAT);
        CHECK(p.depth.state == FFX_API_RESOURCE_STATE_COMPUTE_READ && p.motionVectors.description.width == 1600);
        CHECK(p.jitterOffset.x == e.jitterPx.x && p.motionVectorScale.y == e.motionScale.y);
        CHECK(p.cameraNear == e.nearPlane && p.cameraFar == e.farPlane && p.cameraFovAngleVertical == e.fovYRadians);
        CHECK(p.viewSpaceToMetersFactor == e.unitsToMeters && p.frameTimeDelta == mock.expected->deltaMs);
    } else {
        const Eye& e = next(ctx,2);
        CHECK(h->type == FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION);
        const auto& g = *reinterpret_cast<const ffxDispatchDescFrameGeneration*>(h);
        CHECK(g.frameID == e.frame && g.commandList == commands && g.numGeneratedFrames == 1);
        CHECK(g.presentColor.resource == e.color.resource && g.outputs[0].resource == e.output.resource);
        CHECK(!g.outputs[1].resource && !g.outputs[2].resource && !g.outputs[3].resource);
        CHECK(g.outputs[0].description.usage == FFX_API_RESOURCE_USAGE_UAV);
        CHECK(g.outputs[0].state == FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        CHECK(g.reset == mock.expectReset && g.generationRect.width == 2048);
        CHECK(g.backbufferTransferFunction == FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB);
    }
    return mock.failCall == mock.calls ? FFX_API_RETURN_ERROR_RUNTIME_ERROR : 0;
}
const Api functions{create,destroy,query,configure,dispatch};

Texture texture(int token, DXGI_FORMAT format, UINT size, bool output = false) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = d.Height = size;
    d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = format;
    if (output) d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    return {reinterpret_cast<ID3D12Resource*>(&tokens[token]), device, d,
            output ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
}
Pair pair(uint64_t frame) {
    Pair p{};
    p.list = {commands,device};
    p.deltaMs = 13.889f;
    for (int i = 0; i < 2; ++i) {
        auto& e = p.eyes[i];
        e.frame = frame;
        e.color = texture(2+4*i, config.colorFormat, 2048);
        e.depth = texture(3+4*i, DXGI_FORMAT_R32_FLOAT, 1600);
        e.motion = texture(4+4*i, DXGI_FORMAT_R16G16_FLOAT, 1600);
        e.output = texture(5+4*i, config.colorFormat, 2048, true);
        e.jitterPx = {i ? -0.25f : 0.25f,0.12f};
        e.motionScale = {1600.f,1600.f};
        e.nearPlane = 10.f;
        e.farPlane = 100000.f;
        e.fovYRadians = i ? 1.6f : 1.55f;
        e.unitsToMeters = .01f;
    }
    return p;
}

void setupTests() {
    StereoFI f;
    CHECK(!Api::fromTrustedModule(nullptr).complete());
    CHECK(f.initialize({},device,config) == Status::missingApi);
    CHECK(f.initialize(functions,nullptr,config) == Status::invalidConfig);
    Config wrong = config;
    wrong.colorFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
    CHECK(f.initialize(functions,device,wrong) == Status::invalidConfig);
    wrong = config;
    wrong.render.width = 4096;
    CHECK(f.initialize(functions,device,wrong) == Status::invalidConfig);
    mock.failQuery = true;
    CHECK(f.initialize(functions,device,config) == Status::unsupported);
    mock = {}; mock.unsupported = true;
    CHECK(f.initialize(functions,device,config) == Status::unsupported);
    mock = {}; mock.overflow = true;
    CHECK(f.initialize(functions,device,config) == Status::unsupported);
    CHECK(!mock.creates);
    for (int failure = 1; failure <= 2; ++failure) {
        mock = {}; mock.failCreate = failure;
        CHECK(f.initialize(functions,device,config) == Status::createFailed);
        CHECK(f.failedEye() == failure-1 && f.lastError() == FFX_API_RETURN_ERROR_MEMORY);
        CHECK(mock.destroys == failure-1);
    }
    mock = {}; mock.failDestroy = 1;
    CHECK(f.initialize(functions,device,config) == Status::ok);
    CHECK(f.shutdown(0) == Status::destroyFailed && mock.destroys == 2);
    CHECK(f.shutdown(0) == Status::destroyFailed && mock.destroys == 2);
    CHECK(f.initialize(functions,device,config) == Status::destroyFailed);
}
void historyTests() {
    mock = {};
    StereoFI f;
    CHECK(f.initialize(functions,device,config) == Status::ok);
    CHECK(f.initialize(functions,device,config) == Status::busy);
    auto run = [&](uint64_t frame, uint64_t signal, bool warm, bool rightCut=false) {
        Pair p = pair(frame);
        p.eyes[1].cut = rightCut;
        mock.expected = &p;
        mock.expectReset = warm;
        CHECK(f.record(p,signal-1,signal) == (warm ? Status::recordedWarmup : Status::recordedPair));
        CHECK(!f.ready(frame,signal-1) && !f.ready(frame,UINT64_MAX));
        CHECK(!f.ready(frame-1,signal) && f.ready(frame,signal) == !warm);
    };
    run(60,1,true);
    CHECK(f.record(pair(61),0,2) == Status::busy && f.shutdown(0) == Status::busy);
    run(61,2,false);
    run(62,3,true,true);
    run(63,4,false);
    run(65,5,true);
    run(66,6,false);
    f.reset();
    CHECK(!f.ready(66,6));
    run(67,7,true);
    run(68,8,false);
    CHECK(f.record(pair(68),8,9) == Status::invalidPair);
    run(69,9,true);
    run(70,10,false);
    f.reset();
    CHECK(f.record(pair(1),9,11) == Status::busy);
    run(1,11,true);
    run(2,12,false);
    CHECK(mock.calls == 72);
    f.discardUnsubmitted();
    CHECK(!f.ready(2,12) && f.record(pair(3),12,13) == Status::notReady);
    CHECK(f.shutdown(11) == Status::ok && mock.destroys == 2);
}
void invalidTests() {
    mock = {};
    StereoFI f;
    CHECK(f.initialize(functions,device,config) == Status::ok);
    auto reject = [&](auto mutation) {
        Pair p = pair(12);
        mutation(p);
        CHECK(f.record(p,0,1) == Status::invalidPair);
    };
    reject([](Pair& p){ p.eyes[1].frame--; });
    reject([](Pair& p){ p.eyes[1].depth = p.eyes[0].depth; });
    reject([](Pair& p){ p.eyes[0].output.resource = p.eyes[0].color.resource; });
    reject([](Pair& p){ p.eyes[0].motion.desc.Format = DXGI_FORMAT_R16G16_UINT; });
    reject([](Pair& p){ p.eyes[1].motion.desc.Format = DXGI_FORMAT_R32G32_FLOAT; });
    reject([](Pair& p){ p.eyes[0].motionScale.x = 0; });
    reject([](Pair& p){ p.eyes[1].fovYRadians = std::numeric_limits<float>::quiet_NaN(); });
    reject([](Pair& p){ p.eyes[1].depth.desc.Width++; });
    reject([](Pair& p){ p.eyes[1].depth.desc.SampleDesc.Count = 2; });
    reject([](Pair& p){ p.eyes[1].color.desc.DepthOrArraySize = 2; });
    reject([](Pair& p){ p.eyes[1].motion.desc.MipLevels = 2; });
    reject([](Pair& p){ p.eyes[1].motion.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE; });
    reject([](Pair& p){ p.eyes[1].color.desc.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE; });
    reject([](Pair& p){ p.eyes[1].output.desc.Flags = D3D12_RESOURCE_FLAG_NONE; });
    reject([](Pair& p){ p.eyes[1].output.device = nullptr; });
    reject([](Pair& p){ p.list.commands = nullptr; });
    reject([](Pair& p){ p.deltaMs = std::numeric_limits<float>::infinity(); });
    CHECK(f.record(pair(12),1,1) == Status::invalidPair);
    CHECK(mock.calls == 0 && f.shutdown(0) == Status::ok);
}
void failureTests() {
    // Every possible single-eye failure must block both outputs and future work.
    for (int i = 0; i < 6; ++i) {
        mock = {};
        StereoFI f;
        CHECK(f.initialize(functions,device,config) == Status::ok);
        Pair p = pair(1);
        mock.expected = &p;
        CHECK(f.record(p,0,1) == Status::recordedWarmup);
        p = pair(2);
        mock.expectReset = false;
        mock.failCall = 7+i;
        CHECK(f.record(p,1,2) == (i < 2 ? Status::configureFailed :
                                  i < 4 ? Status::prepareFailed : Status::dispatchFailed));
        CHECK(f.failedEye() == i%2 && f.lastError() == FFX_API_RETURN_ERROR_RUNTIME_ERROR);
        CHECK(!f.ready(2,2) && f.record(pair(3),2,3) == Status::notReady);
        CHECK(f.shutdown(1) == Status::ok && mock.destroys == 2);
    }
}
}
int main() {
    setupTests();
    historyTests();
    invalidTests();
    failureTests();
    std::puts("AMD SDK v1.1.3 FI CPU mock PASS: 2 contexts, 12 pairs, 18 rejects, 6 injected stage failures. No GPU.");
}
