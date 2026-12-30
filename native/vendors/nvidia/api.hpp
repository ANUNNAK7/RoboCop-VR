#pragma once
#include "dlssg.hpp"
#include <type_traits>

namespace rcvr::nvidia {

// MSVC builds the optional bridge, Zig or MSVC can call these C ABI functions.
// The module never allocates memory that the caller has to free itself.
struct ApiV1 {
    std::uint32_t configSize, pairSize, resultSize;
    void (__cdecl *open)(const Config*, ID3D12GraphicsCommandList*, StereoFg**, Result*);
    void (__cdecl *record)(StereoFg*, const Pair*, ID3D12GraphicsCommandList*, Result*);
    unsigned (__cdecl *acceptCompleted)(StereoFg*, const Result*, std::uint64_t, unsigned, unsigned);
    void (__cdecl *reset)(StereoFg*);
    void (__cdecl *closeAfterGpuIdle)(StereoFg*, Result*);
};
using GetApiV1 = const ApiV1* (__cdecl*)();
inline bool compatible(const ApiV1* api) {
    return api && api->configSize == sizeof(Config) && api->pairSize == sizeof(Pair)
        && api->resultSize == sizeof(Result) && api->open && api->record && api->acceptCompleted
        && api->reset && api->closeAfterGpuIdle;
}
static_assert(sizeof(void*) == 8 && std::is_standard_layout_v<Pair> && std::is_trivially_copyable_v<Pair>);
static_assert(std::is_standard_layout_v<Config> && std::is_trivially_copyable_v<Config>);
static_assert(std::is_standard_layout_v<Result> && std::is_trivially_copyable_v<Result>);
} // namespace rcvr::nvidia
