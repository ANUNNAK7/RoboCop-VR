#include "api.hpp"
#include <new>

namespace {
using namespace rcvr::nvidia;
void __cdecl start(const Config* cfg, ID3D12GraphicsCommandList* list, StereoFg** out, Result* result) {
    if (!result) return;
    *result = {Status::invalidConfig};
    if (!cfg || !out || *out) return;
    *out = new (std::nothrow) StereoFg;
    if (!*out) {
        *result = {Status::unavailable};
        return;
    }
    try { *result = (*out)->open(*cfg, list); }
    catch (...) { *result = {Status::createFailed}; }
    // Keep an owner for any partial creation until the list is safely discarded.
    if (result->status != Status::ok && result->status != Status::createFailed) {
        delete *out;
        *out = nullptr;
    }
}
void __cdecl submit(StereoFg* owner, const Pair* inputs, ID3D12GraphicsCommandList* list, Result* result) {
    if (!result) return;
    *result = {Status::notReady};
    if (owner && inputs) *result = owner->record(*inputs, list);
}
void __cdecl invalidate(StereoFg* owner) {
    if (owner) owner->reset();
}
unsigned __cdecl accept(StereoFg* owner, const Result* job, std::uint64_t frame, unsigned left, unsigned right) {
    return owner && job && owner->acceptCompleted(*job, frame, left, right);
}
void __cdecl closeSession(StereoFg* owner, Result* result) {
    auto status = owner ? owner->closeAfterGpuIdle() : Result{Status::ok};
    delete owner;
    if (result) *result = status;
}
constexpr ApiV1 api{sizeof(Config), sizeof(Pair), sizeof(Result), start, submit, accept, invalidate, closeSession};
}

extern "C" __declspec(dllexport) const rcvr::nvidia::ApiV1* __cdecl rcvrDlssgGetApiV1() {
    return &api;
}
