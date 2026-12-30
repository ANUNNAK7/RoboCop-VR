#pragma once

// AMD FidelityFX SDK v1.1.3, ffx-api/include/ffx_api. No static runtime dependency.
// Only use on the render thread with app-owned resources and a dedicated list.
#include <windows.h>
#include <dx12/ffx_api_dx12.h>
#include <ffx_framegeneration.h>
#include <cmath>
#include <cstring>

namespace rcvr::amd {

static_assert(sizeof(void*) == 8 && sizeof(ffxCreateContextDescFrameGeneration) == 40 &&
              sizeof(ffxConfigureDescFrameGeneration) == 144 &&
              sizeof(ffxDispatchDescFrameGenerationPrepare) == 184 &&
              sizeof(ffxDispatchDescFrameGeneration) == 312,
              "Use the pinned FidelityFX v1.1.3 x64 headers and default alignment");

struct Api {
    PfnFfxCreateContext create{};
    PfnFfxDestroyContext destroy{};
    PfnFfxQuery query{};
    PfnFfxConfigure configure{};
    PfnFfxDispatch dispatch{};

    bool complete() const { return create && destroy && query && configure && dispatch; }

    // Module identity and lifetime belong to the caller. Never search the DLL path.
    static Api fromTrustedModule(HMODULE module) {
        Api api{};
        if (!module) return api;
        auto bind = [&](auto& fn, const char* name) {
            FARPROC address = GetProcAddress(module, name);
            static_assert(sizeof(fn) == sizeof(address));
            std::memcpy(&fn, &address, sizeof(fn));
        };
        bind(api.create, "ffxCreateContext");
        bind(api.destroy, "ffxDestroyContext");
        bind(api.query, "ffxQuery");
        bind(api.configure, "ffxConfigure");
        bind(api.dispatch, "ffxDispatch");
        return api;
    }
};

// The frame interpolation provider in SDK v1.1.3 is 1.1.2. Do not select
// another DLL's default provider or allow driver overrides implicitly.
inline constexpr uint64_t fiProvider = (0xF6000000ull << 32) | (1u << 22) | (1u << 12) | 2u;

struct Config {
    FfxApiDimensions2D display{}; // single eye, SDR sRGB transfer, HUD excluded
    FfxApiDimensions2D render{};  // depth and decoded motion vector resolution
    DXGI_FORMAT colorFormat{DXGI_FORMAT_UNKNOWN};
    bool reversedZ{}, infiniteFar{}, motionIncludesJitter{};
};

struct Texture {
    ID3D12Resource* resource{};
    ID3D12Device* device{};
    D3D12_RESOURCE_DESC desc{};
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};

    // Once per allocation. No COM calls or probing engine objects on the hot path.
    static Texture owned(ID3D12Resource* r, ID3D12Device* device, D3D12_RESOURCE_STATES state) {
        ID3D12Device* owner = nullptr;
        if (!r || !device || FAILED(r->GetDevice(IID_PPV_ARGS(&owner))) || !owner) return {};
        const bool same = owner == device;
        owner->Release();
        if (!same) return {};
        return {r, device, r->GetDesc(), state};
    }
};

struct List {
    ID3D12GraphicsCommandList* commands{};
    ID3D12Device* device{};

    static List owned(ID3D12GraphicsCommandList* cmds, ID3D12Device* device) {
        ID3D12Device* owner = nullptr;
        if (!cmds || !device || cmds->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            FAILED(cmds->GetDevice(IID_PPV_ARGS(&owner))) || !owner) return {};
        const bool same = owner == device;
        owner->Release();
        if (!same) return {};
        return {cmds, device};
    }
};

struct Eye {
    uint64_t frame{}; // common source frame sequence, starts at one
    Texture color{}, depth{}, motion{}, output{};
    FfxApiFloatCoords2D jitterPx{};
    FfxApiFloatCoords2D motionScale{}; // decoded current->previous vectors to pixels
    float nearPlane{}, farPlane{}, fovYRadians{}, unitsToMeters{};
    bool cut{};
};
struct Pair {
    Eye eyes[2]{};
    List list{};
    float deltaMs{};
};

enum class Status {
    ok, missingApi, invalidConfig, unsupported, createFailed, notReady,
    invalidPair, busy, configureFailed, prepareFailed, dispatchFailed,
    recordedWarmup, recordedPair, destroyFailed
};

class StereoFI {
    Api api{};
    Config cfg{};
    ID3D12Device* device{};
    struct Context {
        ffxContext handle{};
        // The API contract retains create-time pointer targets through destruction.
        ffxOverrideVersion version{};
        ffxCreateBackendDX12Desc backend{};
        ffxCreateContextDescFrameGeneration desc{};
    } sides[2]{};
    uint64_t source{}, fence{};
    bool active{}, resetBoth{true}, publishable{}, destroyError{};
    ffxReturnCode_t error{};
    int errorEye{-1};

    static bool validSize(FfxApiDimensions2D d) {
        return d.width >= 64 && d.height >= 64 &&
               d.width <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION &&
               d.height <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    }
    static bool validConfig(const Config& c) {
        return validSize(c.display) && validSize(c.render) &&
               c.render.width <= c.display.width && c.render.height <= c.display.height &&
               (c.colorFormat == DXGI_FORMAT_R8G8B8A8_UNORM ||
                c.colorFormat == DXGI_FORMAT_R10G10B10A2_UNORM);
    }
    bool supported() {
        uint64_t ids[16]{}, count = 16;
        ffxQueryDescGetVersions query{};
        query.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
        query.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
        query.device = device;
        query.outputCount = &count;
        query.versionIds = ids;
        error = api.query(nullptr, &query.header);
        if (error || count > 16) return false;
        for (uint64_t i = 0; i < count; ++i) if (ids[i] == fiProvider) return true;
        return false;
    }
    bool validTexture(const Texture& t, FfxApiDimensions2D size, DXGI_FORMAT fmt, bool output = false) const {
        const auto& d = t.desc;
        if (!t.resource || t.device != device || d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            d.Width != size.width || d.Height != size.height || d.Format != fmt ||
            d.DepthOrArraySize != 1 || d.MipLevels != 1 || d.SampleDesc.Count != 1 ||
            d.SampleDesc.Quality || (d.Flags & (D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE |
                                              D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))) return false;
        if (output) return (d.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) &&
                           t.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        return t.state == D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }
    bool valid(const Pair& p) const {
        if (!p.list.commands || p.list.device != device ||
            !std::isfinite(p.deltaMs) || p.deltaMs <= 0 || p.deltaMs > 100 ||
            !p.eyes[0].frame || p.eyes[0].frame <= source || p.eyes[0].frame != p.eyes[1].frame ||
            p.eyes[0].motion.desc.Format != p.eyes[1].motion.desc.Format)
            return false;
        ID3D12Resource* used[8]{};
        int count = 0;
        for (const auto& e : p.eyes) {
            const auto mv = e.motion.desc.Format;
            if ((mv != DXGI_FORMAT_R16G16_FLOAT && mv != DXGI_FORMAT_R32G32_FLOAT) ||
                !validTexture(e.color, cfg.display, cfg.colorFormat) ||
                !validTexture(e.depth, cfg.render, DXGI_FORMAT_R32_FLOAT) ||
                !validTexture(e.motion, cfg.render, mv) ||
                !validTexture(e.output, cfg.display, cfg.colorFormat, true)) return false;
            if (!(e.nearPlane > 0 && e.farPlane > e.nearPlane && std::isfinite(e.farPlane) &&
                  e.fovYRadians > 0 && e.fovYRadians < 3.14159265f &&
                  e.unitsToMeters > 0 && std::isfinite(e.unitsToMeters) &&
                  std::abs(e.jitterPx.x) <= 1 && std::abs(e.jitterPx.y) <= 1 &&
                  e.motionScale.x && e.motionScale.y &&
                  std::isfinite(e.motionScale.x) && std::isfinite(e.motionScale.y))) return false;
            ID3D12Resource* textures[] = {e.color.resource, e.depth.resource, e.motion.resource, e.output.resource};
            for (auto* tex : textures) {
                for (int j = 0; j < count; ++j) if (used[j] == tex) return false;
                used[count++] = tex;
            }
        }
        return true;
    }
    static FfxApiResource wrap(const Texture& t) {
        FfxApiResource r{};
        r.resource = t.resource;
        r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
        r.description.format = ffxApiGetSurfaceFormatDX12(t.desc.Format);
        r.description.width = static_cast<uint32_t>(t.desc.Width);
        r.description.height = t.desc.Height;
        r.description.depth = r.description.mipCount = 1;
        if (t.desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)
            r.description.usage = FFX_API_RESOURCE_USAGE_UAV;
        r.state = t.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS ?
                  FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_COMPUTE_READ;
        return r;
    }
    Status fail(Status status, int eye) {
        active = false;
        publishable = false;
        resetBoth = true;
        errorEye = eye;
        return status;
    }
public:
    StereoFI() = default;
    StereoFI(const StereoFI&) = delete;
    StereoFI& operator=(const StereoFI&) = delete;

    // Explicit shutdown() is required after GPU completion and before DLL unload.
    ffxReturnCode_t lastError() const { return error; }
    int failedEye() const { return errorEye; }
    // Explicit transition to a new scene may restart the engine's frame counter.
    // Retain the fence so the previous GPU work cannot be overwritten.
    void reset() { source = 0; resetBoth = true; publishable = false; }

    Status initialize(Api functions, ID3D12Device* d, Config config) {
        if (destroyError) return Status::destroyFailed;
        if (active || sides[0].handle || sides[1].handle) return Status::busy;
        if (!functions.complete()) return Status::missingApi;
        if (!d || !validConfig(config)) return Status::invalidConfig;
        cfg = config;
        device = d;
        api = functions;
        errorEye = -1;
        if (!supported()) return Status::unsupported;
        for (int i = 0; i != 2; ++i) {
            auto& s = sides[i];
            s.version = {{FFX_API_DESC_TYPE_OVERRIDE_VERSION, nullptr}, fiProvider};
            s.backend = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12, &s.version.header}, device};
            s.desc = {};
            s.desc.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &s.backend.header};
            s.desc.displaySize = cfg.display;
            s.desc.maxRenderSize = cfg.render;
            s.desc.backBufferFormat = ffxApiGetSurfaceFormatDX12(cfg.colorFormat);
            if (cfg.reversedZ) s.desc.flags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
            if (cfg.infiniteFar) s.desc.flags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE;
            if (cfg.motionIncludesJitter) s.desc.flags |= FFX_FRAMEGENERATION_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION;
            error = api.create(&s.handle, &s.desc.header, nullptr);
            if (error || !s.handle) {
                // Error results do not transfer ownership of a partially created context.
                s.handle = nullptr;
                if (shutdown(0) != Status::ok) return Status::destroyFailed;
                return fail(Status::createFailed, i);
            }
        }
        active = true;
        reset();
        return Status::ok;
    }

    // Single queue, one stereo pair in flight. No wait, Present, OpenXR calls or queue submission.
    // On any SDK failure discard this dedicated list and recreate both contexts.
    Status record(const Pair& p, uint64_t completedFence, uint64_t nextSignal) {
        if (!active || completedFence == UINT64_MAX) return Status::notReady;
        if (completedFence < fence) return Status::busy;
        if (!valid(p) || nextSignal <= completedFence || nextSignal == UINT64_MAX) {
            resetBoth = true;
            publishable = false;
            return Status::invalidPair;
        }
        const uint64_t frame = p.eyes[0].frame;
        const bool cut = resetBoth || frame != source + 1 || p.eyes[0].cut || p.eyes[1].cut;
        const FfxApiRect2D rect{0, 0, static_cast<int32_t>(cfg.display.width),
                                     static_cast<int32_t>(cfg.display.height)};
        publishable = false;
        for (int i = 0; i != 2; ++i) {
            ffxConfigureDescFrameGeneration c{};
            c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            c.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
            c.frameGenerationEnabled = true;
            c.generationRect = rect;
            c.frameID = frame;
            error = api.configure(&sides[i].handle, &c.header);
            if (error) return fail(Status::configureFailed, i);
        }
        for (int i = 0; i != 2; ++i) {
            const Eye& e = p.eyes[i];
            ffxDispatchDescFrameGenerationPrepare prep{};
            prep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
            prep.commandList = p.list.commands;
            prep.frameID = frame;
            prep.renderSize = cfg.render;
            prep.jitterOffset = e.jitterPx;
            prep.motionVectorScale = e.motionScale;
            prep.frameTimeDelta = p.deltaMs;
            prep.cameraNear = e.nearPlane;
            prep.cameraFar = e.farPlane;
            prep.cameraFovAngleVertical = e.fovYRadians;
            prep.viewSpaceToMetersFactor = e.unitsToMeters;
            prep.depth = wrap(e.depth);
            prep.motionVectors = wrap(e.motion);
            error = api.dispatch(&sides[i].handle, &prep.header);
            if (error) return fail(Status::prepareFailed, i);
        }
        for (int i = 0; i != 2; ++i) {
            const Eye& e = p.eyes[i];
            ffxDispatchDescFrameGeneration gen{};
            gen.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
            gen.commandList = p.list.commands;
            gen.presentColor = wrap(e.color);
            gen.outputs[0] = wrap(e.output);
            gen.numGeneratedFrames = 1;
            gen.reset = cut;
            gen.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
            gen.generationRect = rect;
            gen.frameID = frame;
            error = api.dispatch(&sides[i].handle, &gen.header);
            if (error) return fail(Status::dispatchFailed, i);
        }
        resetBoth = false;
        source = frame;
        fence = nextSignal;
        publishable = !cut;
        return cut ? Status::recordedWarmup : Status::recordedPair;
    }

    bool ready(uint64_t sourceFrame, uint64_t completedFence) const {
        return active && publishable && sourceFrame == source &&
               completedFence != UINT64_MAX && completedFence >= fence;
    }
    // Only if caller discarded the dedicated list BEFORE ExecuteCommandLists.
    void discardUnsubmitted() {
        active = false;
        fence = 0;
        reset();
    }
    Status shutdown(uint64_t completedFence) {
        // The AMD provider destroys resources in phases. A failed destructor
        // may already have released some, so never call it twice on that handle.
        if (destroyError) return Status::destroyFailed;
        if (completedFence < fence || completedFence == UINT64_MAX) return Status::busy;
        active = false;
        reset();
        source = fence = 0;
        Status result = Status::ok;
        for (int i = 1; i >= 0; --i) {
            auto& s = sides[i];
            if (!s.handle) continue;
            const auto rc = api.destroy(&s.handle, nullptr);
            if (rc) {
                error = rc;
                errorEye = i;
                destroyError = true;
                result = Status::destroyFailed;
            } else s.handle = nullptr;
        }
        return result;
    }
};

} // namespace rcvr::amd
