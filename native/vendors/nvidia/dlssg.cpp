#include "platform.hpp"
#include <nvsdk_ngx_helpers_dlssg_d3d.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace rcvr::nvidia {
namespace {
// NGX calls are serialized by the one owning render thread. Sharing process
// state with an already initialized game runtime is explicitly unsupported.
std::atomic_flag occupied = ATOMIC_FLAG_INIT;

bool validGuid(const char* guid) {
    if (!guid || std::strlen(guid) != 36) return false;
    bool nonzero = false;
    for (unsigned i = 0; i != 36; ++i) {
        const char c = guid[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
            nonzero |= c != '0';
        }
    }
    return nonzero;
}

bool colorFormat(DXGI_FORMAT format) {
    return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM
        || format == DXGI_FORMAT_R10G10B10A2_UNORM || format == DXGI_FORMAT_R16G16B16A16_FLOAT;
}
bool valid(const Config& c) {
    constexpr auto maxSize = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    return c.device && validGuid(c.projectGuid) && c.hostVersion && *c.hostVersion
        && c.dataDirectory && c.trustedFeatureFolder && colorFormat(c.colorFormat)
        && c.width && c.height && c.renderWidth && c.renderHeight
        && c.width <= maxSize && c.height <= maxSize && c.renderWidth <= maxSize && c.renderHeight <= maxSize;
}
template<unsigned N>
bool finite(const float (&v)[N]) {
    for (auto x : v) if (!std::isfinite(x)) return false;
    return true;
}
bool inversePair(const float a[4][4], const float b[4][4]) {
    for (unsigned y = 0; y != 4; ++y) {
        for (unsigned x = 0; x != 4; ++x) {
            double v = 0;
            for (unsigned i = 0; i != 4; ++i) v += double(a[y][i]) * b[i][x];
            if (!std::isfinite(v) || std::abs(v - (x == y ? 1.0 : 0.0)) > 0.02) return false;
        }
    }
    return true;
}
float dot(const float* a, const float* b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
bool valid(const Camera& c) {
    return std::isfinite(c.nearPlane) && std::isfinite(c.farPlane) && c.nearPlane > 0 && c.farPlane > c.nearPlane
        && c.fovRadians > 0 && c.fovRadians < 3.141593f && c.aspect > 0 && std::isfinite(c.aspect)
        && finite(c.position) && finite(c.pinhole) && finite(c.jitter)
        && std::abs(dot(c.up, c.up) - 1) < .02f && std::abs(dot(c.right, c.right) - 1) < .02f
        && std::abs(dot(c.forward, c.forward) - 1) < .02f && std::abs(dot(c.up, c.right)) < .02f
        && std::abs(dot(c.forward, c.right)) < .02f && std::abs(dot(c.up, c.forward)) < .02f
        && inversePair(c.viewToClip, c.clipToView) && inversePair(c.clipToPrevious, c.previousToClip);
}
bool texture(const D3D12_RESOURCE_DESC& d) {
    return d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.DepthOrArraySize == 1
        && d.MipLevels == 1 && d.SampleDesc.Count == 1;
}
bool validEye(const Config& c, const Eye& e) {
    if (!valid(e.camera) || !finite(e.motionToPixels) || !e.motionToPixels[0] || !e.motionToPixels[1]) return false;
    auto readable = [&](const Input& v, unsigned width, unsigned height, D3D12_RESOURCE_DESC& d) {
        return v.resource && v.state == D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
            && detail::describe(c.device, v.resource, d) && texture(d)
            && !(d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)
            && std::uint64_t(v.x) + width <= d.Width && std::uint64_t(v.y) + height <= d.Height;
    };
    auto writable = [&](const Output& v, D3D12_RESOURCE_DESC& d) {
        return v.resource && v.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS
            && detail::describe(c.device, v.resource, d) && (d.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    };
    D3D12_RESOURCE_DESC d{};
    return readable(e.color, c.width, c.height, d) && d.Format == c.colorFormat
        && readable(e.depth, c.renderWidth, c.renderHeight, d)
        && (d.Format == DXGI_FORMAT_R32_FLOAT || d.Format == DXGI_FORMAT_R16_UNORM)
        && readable(e.motion, c.renderWidth, c.renderHeight, d)
        && (d.Format == DXGI_FORMAT_R16G16_FLOAT || d.Format == DXGI_FORMAT_R32G32_FLOAT)
        && writable(e.interpolated, d) && texture(d) && d.Format == c.colorFormat
        && d.Width == c.width && d.Height == c.height
        && writable(e.disable, d) && d.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && d.Width >= 4;
}
bool overlap(const Input& a, const Input& b, unsigned width, unsigned height) {
    return a.resource == b.resource && a.x < std::uint64_t(b.x) + width && b.x < std::uint64_t(a.x) + width
        && a.y < std::uint64_t(b.y) + height && b.y < std::uint64_t(a.y) + height;
}
bool alias(const Config& c, const Eye& l, const Eye& r) {
    // Both eyes may read a common atlas, never the same source rect. Output
    // textures/buffers must not be shared with each other or any input.
    if (overlap(l.color,r.color,c.width,c.height) || overlap(l.depth,r.depth,c.renderWidth,c.renderHeight)
        || overlap(l.motion,r.motion,c.renderWidth,c.renderHeight)) return true;
    ID3D12Resource* all[] = { l.interpolated.resource, r.interpolated.resource, l.disable.resource, r.disable.resource,
        l.color.resource, l.depth.resource, l.motion.resource, r.color.resource, r.depth.resource, r.motion.resource };
    for (unsigned i = 0; i != 4; ++i)
        for (unsigned j = i + 1; j != 10; ++j)
            if (all[i] == all[j]) return true;
    return false;
}

void fill(NVSDK_NGX_DLSSG_Opt_Eval_Params& o, const Config& cfg, const Eye& e, bool reset) {
    const auto& c = e.camera;
    o = {};
    o.multiFrameCount = o.multiFrameIndex = 1;
    o.depthInverted = cfg.reversedZ;
    o.colorBuffersHDR = cfg.hdr;
    o.cameraMotionIncluded = true;
    o.motionVectorsInvalidValue = (std::numeric_limits<float>::max)();
    o.reset = reset;
    for (unsigned i = 0; i < 4; ++i) o.clipToLensClip[i][i] = 1;
    std::memcpy(o.cameraViewToClip, c.viewToClip, sizeof c.viewToClip);
    std::memcpy(o.clipToCameraView, c.clipToView, sizeof c.clipToView);
    std::memcpy(o.clipToPrevClip, c.clipToPrevious, sizeof c.clipToPrevious);
    std::memcpy(o.prevClipToClip, c.previousToClip, sizeof c.previousToClip);
    std::memcpy(o.jitterOffset, c.jitter, sizeof c.jitter);
    std::memcpy(o.cameraPinholeOffset, c.pinhole, sizeof c.pinhole);
    std::memcpy(o.mvecScale, e.motionToPixels, sizeof e.motionToPixels);
    std::memcpy(o.cameraPos, c.position, sizeof c.position);
    std::memcpy(o.cameraUp, c.up, sizeof c.up);
    std::memcpy(o.cameraRight, c.right, sizeof c.right);
    std::memcpy(o.cameraFwd, c.forward, sizeof c.forward);
    o.cameraNear = c.nearPlane;
    o.cameraFar = c.farPlane;
    o.cameraFOV = c.fovRadians;
    o.cameraAspectRatio = c.aspect;
    o.backbufferSubrectBase = {e.color.x, e.color.y};
    o.outputInterpSubrectBase = {0, 0};
    o.backbufferSubrectSize = o.outputInterpSubrectSize = {cfg.width, cfg.height};
    o.depthSubrectBase = {e.depth.x, e.depth.y};
    o.mvecsSubrectBase = {e.motion.x, e.motion.y};
    o.depthSubrectSize = o.mvecsSubrectSize = {cfg.renderWidth, cfg.renderHeight};
}
}

struct StereoFg::Context {
    Config config{};
    NVSDK_NGX_FeatureCommonInfo common{};
    struct Instance {
        NVSDK_NGX_Handle* handle{};
        NVSDK_NGX_Parameter* params{};
        NVSDK_NGX_DLSSG_Opt_Eval_Params options{};
    } eyes[2];
    bool ready{};
    std::uint64_t previous{}, discardThrough{};
};

StereoFg::~StereoFg() { closeAfterGpuIdle(); }

Result StereoFg::open(const Config& cfg, ID3D12GraphicsCommandList* list) {
    if (ctx_ || !valid(cfg)) return {Status::invalidConfig};
    if (!detail::validList(cfg.device, list)) return {Status::invalidCommandList};
    if (!detail::compatibleRuntime(cfg)) return {Status::incompatibleSdk};
    if (occupied.test_and_set()) return {Status::unavailable};
    ctx_ = new (std::nothrow) Context{};
    if (!ctx_) { occupied.clear(); return {Status::unavailable}; }
    ctx_->config = cfg;
    ctx_->common.PathListInfo = {&ctx_->config.trustedFeatureFolder, 1};
    auto result = NVSDK_NGX_D3D12_Init_with_ProjectID(cfg.projectGuid, NVSDK_NGX_ENGINE_TYPE_CUSTOM,
        cfg.hostVersion, cfg.dataDirectory, cfg.device, &ctx_->common);
    if (NVSDK_NGX_FAILED(result)) {
        delete ctx_;
        ctx_ = nullptr;
        occupied.clear();
        return {Status::unavailable, unsigned(result)};
    }
    NVSDK_NGX_Parameter* caps = nullptr;
    result = NVSDK_NGX_D3D12_GetCapabilityParameters(&caps);
    int available = 0;
    if (NVSDK_NGX_SUCCEED(result) && caps) {
        result = NVSDK_NGX_Parameter_GetI(caps, NVSDK_NGX_Parameter_FrameGeneration_Available, &available);
        if (!available) {
            int initCode = 0;
            if (NVSDK_NGX_SUCCEED(NVSDK_NGX_Parameter_GetI(caps,
                    NVSDK_NGX_Parameter_FrameGeneration_FeatureInitResult, &initCode)) && initCode)
                result = static_cast<NVSDK_NGX_Result>(initCode);
        }
    }
    if (caps) {
        const auto freeResult = NVSDK_NGX_D3D12_DestroyParameters(caps);
        if (NVSDK_NGX_FAILED(freeResult)) result = freeResult;
    }
    if (NVSDK_NGX_FAILED(result) || !available) {
        closeAfterGpuIdle();
        return {Status::unavailable, unsigned(result)};
    }
    NVSDK_NGX_DLSSG_Create_Params create{cfg.width, cfg.height, unsigned(cfg.colorFormat),
        cfg.renderWidth, cfg.renderHeight, false};
    for (int i = 0; i != 2; ++i) {
        auto& e = ctx_->eyes[i];
        result = NVSDK_NGX_D3D12_AllocateParameters(&e.params);
        if (NVSDK_NGX_FAILED(result) || !e.params) return {Status::createFailed, unsigned(result), i};
        result = NGX_D3D12_CREATE_DLSSG(list, 1, 1, &e.handle, e.params, &create);
        // A partial creation can leave commands recorded. The caller must
        // discard that list or wait until idle before closeAfterGpuIdle().
        if (NVSDK_NGX_FAILED(result) || !e.handle) return {Status::createFailed, unsigned(result), i};
    }
    reset_ = true;
    ctx_->ready = true;
    return {Status::ok};
}

Result StereoFg::record(const Pair& pair, ID3D12GraphicsCommandList* list) {
    if (!ctx_ || !ctx_->ready) return {Status::notReady};
    const auto& cfg = ctx_->config;
    const auto& l = pair.eyes[0];
    const auto& r = pair.eyes[1];
    const bool reset = reset_ || l.cut || r.cut || l.frame != ctx_->previous + 1;
    reset_ = true; // Any rejected source frame invalidates *both* histories.
    if (!detail::validList(cfg.device, list)) return {Status::invalidCommandList};
    if (!l.frame || l.frame != r.frame || l.index != 0 || r.index != 1 || l.frame <= ctx_->previous)
        return {Status::invalidHistory};
    for (int i = 0; i != 2; ++i)
        if (!validEye(cfg, pair.eyes[i])) return {Status::invalidInput, 0, i};
    if (alias(cfg,l,r)) return {Status::invalidInput};
    for (int i = 0; i != 2; ++i) {
        auto& instance = ctx_->eyes[i];
        const auto& e = pair.eyes[i];
        NVSDK_NGX_D3D12_DLSSG_Eval_Params io{};
        io.pBackbuffer = e.color.resource;
        io.pDepth = e.depth.resource;
        io.pMVecs = e.motion.resource;
        io.pOutputInterpFrame = e.interpolated.resource;
        io.pOutputDisableInterpolation = e.disable.resource;
        fill(instance.options, cfg, e, reset);
        NVSDK_NGX_Parameter_SetUI(instance.params, NVSDK_NGX_DLSSG_Parameter_EvalFlags,
            NVSDK_NGX_DLSSG_EvalFlags_UpdateOnlyInsideExtents);
        const auto result = NGX_D3D12_EVALUATE_DLSSG(list, instance.handle, instance.params, &io, &instance.options);
        if (NVSDK_NGX_FAILED(result)) {
            // Stop the pair on any NGX error. A successful left recording is
            // never sent alone, even if the right context failed afterwards.
            ctx_->ready = false;
            return {Status::evaluateFailed, unsigned(result), i, l.frame};
        }
    }
    if (reset) ctx_->discardThrough = l.frame;
    ctx_->previous = l.frame;
    reset_ = false;
    return {reset ? Status::warmup : Status::recorded, 0, -1, l.frame};
}

void StereoFg::reset() {
    reset_ = true;
    if (ctx_) ctx_->discardThrough = ctx_->previous;
}

bool StereoFg::acceptCompleted(const Result& result, std::uint64_t completedFrame,
                               unsigned leftFlag, unsigned rightFlag) {
    if (!ctx_ || !ctx_->ready || reset_ || result.status != Status::recorded || result.frame != completedFrame
        || result.frame <= ctx_->discardThrough || result.frame > ctx_->previous) return false;
    if ((leftFlag | rightFlag) & 255u) {
        reset(); // Also discard later jobs already queued using inconsistent histories.
        return false;
    }
    ctx_->discardThrough = result.frame;
    return true;
}

Result StereoFg::closeAfterGpuIdle() {
    if (!ctx_) return {Status::ok};
    Result status{Status::ok};
    auto check = [&](NVSDK_NGX_Result r) {
        if (NVSDK_NGX_FAILED(r) && status.status == Status::ok) status = {Status::shutdownFailed, unsigned(r)};
    };
    for (auto& e : ctx_->eyes) {
        if (e.handle) check(NVSDK_NGX_D3D12_ReleaseFeature(e.handle));
        if (e.params) check(NVSDK_NGX_D3D12_DestroyParameters(e.params));
    }
    check(NVSDK_NGX_D3D12_Shutdown1(ctx_->config.device));
    delete ctx_;
    ctx_ = nullptr;
    occupied.clear();
    return status;
}
} // namespace rcvr::nvidia
