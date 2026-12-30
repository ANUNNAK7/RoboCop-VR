// QA extension, compiled only into the local ReShade source build.
using RCVRObserver38 = void (WINAPI *)(reshade::api::command_list *, ID3D12GraphicsCommandList *, ID3D12Device *, UINT, const D3D12_RESOURCE_BARRIER *);
static SRWLOCK rcvr_lock38 = SRWLOCK_INIT;
static RCVRObserver38 rcvr_observer38 = nullptr;
extern "C" __declspec(dllexport) BOOL WINAPI RCVRRegisterLegacy38b(RCVRObserver38 owner, BOOL bind)
{
    if (!owner) return FALSE;
    AcquireSRWLockExclusive(&rcvr_lock38);
    const bool ok = bind ? !rcvr_observer38 : rcvr_observer38 == owner;
    if (ok) rcvr_observer38 = bind ? owner : nullptr;
    ReleaseSRWLockExclusive(&rcvr_lock38);
    return ok;
}
static void rcvr_notify38(reshade::api::command_list *c, ID3D12GraphicsCommandList *raw, ID3D12Device *facade, UINT n, const D3D12_RESOURCE_BARRIER *b)
{
    if (!n || !b) return;
    AcquireSRWLockShared(&rcvr_lock38);
    if (rcvr_observer38) rcvr_observer38(c,raw,facade,n,b);
    ReleaseSRWLockShared(&rcvr_lock38);
}

// A separate event so older observers never receive synthetic barriers.
// Called after the public draw_indexed event and before the actual draw.
static RCVRObserver38 rcvr_indexed40 = nullptr;
extern "C" __declspec(dllexport) BOOL WINAPI RCVRRegisterLegacy40(RCVRObserver38 owner, BOOL bind)
{
    if (!owner) return FALSE;
    AcquireSRWLockExclusive(&rcvr_lock38);
    const bool ok = bind ? !rcvr_indexed40 : rcvr_indexed40 == owner;
    if (ok) rcvr_indexed40 = bind ? owner : nullptr;
    ReleaseSRWLockExclusive(&rcvr_lock38);
    return ok;
}
static void rcvr_index40(reshade::api::command_list *c, ID3D12GraphicsCommandList *raw, ID3D12Device *facade)
{
    AcquireSRWLockShared(&rcvr_lock38);
    if (rcvr_indexed40) rcvr_indexed40(c,raw,facade,0,nullptr);
    ReleaseSRWLockShared(&rcvr_lock38);
}
