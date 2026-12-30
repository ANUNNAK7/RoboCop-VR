#pragma once
#include <windows.h>
#include <string>

namespace rcvr::direct {
// A single host advertises interest in the current local game, which owns
// the textures. Neither process opens the other process or exchanges pointers.
struct alignas(8) Link {
    volatile LONG64 token,pulse,generation,published;
    UINT width,height,format;
    LUID luid;
    LONG64 hwnd;
    volatile LONG64 rows; // equals generation only for a live GPU-written marker mapping
    volatile LONG64 eyeRequest,eyeState; // dimensions + requested mode, readiness
    volatile LONG64 deferred;
    volatile LONG64 eyeGeneration; // equals generation only for a composite made from two UE render targets
};
// The presenter can be three frames ahead of the D3D11 read fence.
// Reserve two more slots for the asynchronous marker and consumer fences.
// Release is cumulative. The reader always selects the latest valid pair.
constexpr int ringSize=5;
// Optional, host-requested CPU metadata for packed UE stereo only. This
// sidecar is independent of Link's ABI and of all shared D3D resources.
constexpr LONG64 requestFamilyTags=1LL<<38;
// Request private pre-UI and depth/velocity copies only for the optional
// frame generation transport. The Direct display itself remains unchanged.
constexpr LONG64 requestVendorPlanes=1LL<<39;
constexpr int familyTagsIndex=ringSize+3;
struct alignas(8) FamilyTags {
    volatile LONG64 generation;
    volatile LONG64 word[ringSize];
    // The old layout is an unchanged prefix. Zero means no exact pose.
    volatile LONG64 pose[ringSize];
};
constexpr LONG64 poseTag(LONG64 seq,UINT id) noexcept {
    return seq>0&&seq<=0x7fffffff&&id?(seq<<32)|LONG64(id):0;
}
constexpr UINT poseCode(LONG64 word,LONG64 seq,int low) noexcept {
    return word>0&&(word>>32)==seq&&low>=0&&low<=255&&int(word&255)==low?UINT(word):0;
}
// A single interlocked operation commits the exact sequence and marker.
// Decline the shortcut on overflow, missing/invalid or out-of-range data.
constexpr LONG64 familyTag(LONG64 seq,int code) noexcept {
    return seq>0&&seq<=0x7fffffff&&code>=0&&code<(1<<26)?
        (seq<<32)|LONG64(code):0;
}
constexpr int familyCode(LONG64 word,LONG64 seq) noexcept {
    return word>0&&(word>>32)==seq&&(word&0xffffffffLL)<(1<<26)?
        int(word&0xffffffffLL):-1;
}
static_assert(familyCode(familyTag(1,0),1)==0);
static_assert(familyCode(familyTag(1,220),1+ringSize)<0);
static_assert(familyCode(familyTag(2,-1),2)<0&&familyTag(1LL<<31,1)==0);
static_assert(familyCode(familyTag(0x7fffffff,0x3ffffff),0x7fffffff)==0x3ffffff);
constexpr LONG64 inspectTargets=1LL<<37; // QA only, observe resource descriptions
constexpr LONG64 requestEyes=1LL<<32, eyesReady=1LL<<12;
// A stop request never changes the resource dimensions. Older hosts
// leave this bit clear. The ack is not a render-target status bit.
// The presenter acknowledges a one-eye image in the actual game buffer.
constexpr LONG64 spectatorRequest=1LL<<36, spectatorReady=1LL<<13;
constexpr LONG64 endEyes=1LL<<35, idleEyes=1LL<<35;
// Count misses in the present stream, but do not switch out of a valid
// stereo generation for a burst of fast, empty Presents between poses.
// Hold only the committed generation. This does not publish a stale frame.
inline bool transientMiss(unsigned count,ULONGLONG elapsedMs) noexcept {
    return elapsedMs<92 && (count<9 || elapsedMs<64);
}
inline bool allQueuesIdle(UINT64 seq,UINT64 published,UINT64 tail,UINT64 returned) noexcept {
    return published!=UINT64_MAX&&published>=seq&&
        (!tail||(returned!=UINT64_MAX&&returned>=tail));
}
inline LONG64 load(volatile LONG64& value){return InterlockedCompareExchange64(&value,0,0);}
inline void store(volatile LONG64& value,LONG64 next){InterlockedExchange64(&value,next);}
inline std::wstring channel(DWORD pid){
    return L"Local\\RCVR5-channel-"+std::to_wstring(pid);
}
inline std::wstring name(LONG64 token,LONG64 generation,int index){
    return L"Local\\RCVR3-gpu-"+std::to_wstring(token)+L"-"+
           std::to_wstring(generation)+L"-"+std::to_wstring(index);
}
}
