#pragma once
#include <d3d12.h>
#include <cstdint>

namespace rcvr::nvidia {

// Experimental NGX DLSS Frame Generation 2x, independent of DXGI Present.
// The standalone D3D12 producer owns the device, command list, resources,
// barriers, queue, fences and display pacing. No ownership of the game's NGX.
struct Config {
    ID3D12Device* device{};
    const char* projectGuid{};             // Actual standalone host project GUID.
    const char* hostVersion{};
    const wchar_t* dataDirectory{};        // Absolute paths, live through shutdown.
    const wchar_t* trustedFeatureFolder{}; // Verified SDK release directory.
    unsigned width{}, height{};            // Final color per eye, not atlas width.
    unsigned renderWidth{}, renderHeight{};// Engine depth and velocity per eye.
    DXGI_FORMAT colorFormat{DXGI_FORMAT_UNKNOWN};
    bool hdr{}, reversedZ{true};
};

struct Camera {
    // Row vectors, row-major matrices, no TAA jitter. Clip transforms must
    // describe the previous *real* frame of this same eye.
    float viewToClip[4][4]{}, clipToView[4][4]{};
    float clipToPrevious[4][4]{}, previousToClip[4][4]{};
    float position[3]{}, up[3]{}, right[3]{}, forward[3]{};
    float nearPlane{}, farPlane{}, fovRadians{}, aspect{};
    float jitter[2]{}, pinhole[2]{};
};

struct Input {
    ID3D12Resource* resource{};
    unsigned x{}, y{}; // Top-left of the aligned eye rect in this resource.
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};
};
struct Output {
    ID3D12Resource* resource{};
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};
};
struct Eye {
    std::uint64_t frame{};                 // Contiguous source ordinal, starts at 1.
    unsigned index{};                      // 0 left, 1 right.
    Input color{}, depth{}, motion{};       // Final color before VR overlays.
    Output interpolated{};                 // Unique per-eye UAV texture.
    Output disable{};                      // Unique >= 4 byte UAV buffer.
    Camera camera{};
    // Scale decoded engine motion to current->previous pixel displacement.
    // Include camera motion and remove jitter before passing this buffer.
    float motionToPixels[2]{1, 1};
    bool cut{};
};
struct Pair {
    Eye eyes[2]{};
};
enum class Status {
    ok, invalidConfig, incompatibleSdk, unavailable, invalidCommandList,
    invalidInput, invalidHistory, createFailed, evaluateFailed, notReady,
    warmup, recorded, shutdownFailed
};
struct Result {
    Status status{Status::notReady};
    unsigned ngxCode{};
    int eye{-1};
    std::uint64_t frame{};

};

// Single serialized owner on the host's render thread. Use a dedicated open
// direct command list. Close and submit creation before recording any frames.
// Never destroy a session until all GPU work referencing it has completed.
class StereoFg {
public:
    StereoFg() = default;
    StereoFg(const StereoFg&) = delete;
    StereoFg& operator=(const StereoFg&) = delete;
    ~StereoFg();
    Result open(const Config&, ID3D12GraphicsCommandList*);
    Result record(const Pair&, ID3D12GraphicsCommandList*);
    // Call on this same thread, in queue order after the GPU fence. A veto
    // from either eye discards the pair and invalidates both histories.
    bool acceptCompleted(const Result&, std::uint64_t completedFrame, unsigned leftFlag, unsigned rightFlag);
    void reset();
    Result closeAfterGpuIdle();
private:
    struct Context;
    Context* ctx_{};
    bool reset_{true};
};
} // namespace rcvr::nvidia
