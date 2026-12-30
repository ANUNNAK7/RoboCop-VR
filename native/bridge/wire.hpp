#pragma once
#include "../core/rig.hpp"
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rcvr {
namespace wire {
// RCV2 is little-endian. Fixed size so the game never needs to parse JSON.
// Contains numbers only. No executable commands, paths or object addresses.
constexpr unsigned live=1, desktop=2, exportPair=4, poseDebug=8;
struct Camera {float x,y,z,pitch,yaw,roll;};
struct Joint {float x,y,z,qx,qy,qz,qw;};
struct Skeleton {
    char magic[4]{};
    std::uint32_t token=0,generation=0;
    float eyeHeight=0,base[9]{};
    struct Arm {
        Joint joints[4]{}; // shoulder, elbow, wrist, optional cuff
        float finger[3]{},edge[3]{};
    } arms[2]{};
    std::uint32_t tail=0;
};
struct IK {
    char magic[4]{};
    std::uint32_t seq=0,generation=0;
    float x=0,y=0,z=0,yaw=0;
    Joint joints[8]{};
    std::uint32_t tail=0;
};
static_assert(sizeof(Skeleton)==328&&sizeof(IK)==256);
struct Packet {
    char magic[4]={'R','C','V','2'};
    std::uint32_t token=0,seq=0,seconds=0;
    std::uint32_t flags=0,width=0,height=0;
    float fov=0;
    Camera camera[7]{}; // head, left eye, right eye, left/right grip, left/right aim
    float buttons[4]{}; // left/right squeeze, left/right index
    std::int64_t predictedNs=0;
    std::uint32_t valid=0,gestures=0,shoulderDraws=0,hipPresses=0,hipDraws=0;
    std::int8_t sticks[4]{}; // left x/y, right x/y, signed normalised bytes
    std::uint32_t endSeq=0,endToken=0;
    IK ik{};
};
static_assert(sizeof(Camera)==24 && sizeof(Packet)==512 && offsetof(Packet,valid)==224
              && offsetof(Packet,sticks)==244 && offsetof(Packet,ik)==256);
// Old 0.2 packets have no bit 7 and are never interpreted as movement.
constexpr std::uint32_t sticksValid=1u<<7;
// In Direct eye packets only, the top bit of the diagnostic hip draw
// counter selects conventional shadows. No gesture or IK bits are reused.
constexpr std::uint32_t stableShadows=1u<<31;
constexpr std::uint32_t fullEffects=1u<<30;
constexpr std::uint32_t familyCinematic=1u<<29; // Family packets only
constexpr std::uint32_t familyScale80=1u<<28;
constexpr std::uint32_t familyReflex=1u<<27;
constexpr std::uint32_t familyShortQueue=1u<<26;
constexpr std::uint32_t familyTextures=1u<<25;
constexpr std::uint32_t familyTaa=1u<<24;
constexpr std::uint32_t familyGraphics=familyTextures|familyTaa;
constexpr std::uint32_t familyPacing=1u<<23;
// Higher bits opt in to interaction. Legacy camera tests and desktop mode
// cannot actuate weapons, even if they animate the fingers.
constexpr std::uint32_t armsValid=1u<<8, previewHands=1u<<9;
// Bits 16..23 carry the chest displacement in sixteenths of a cm.
inline void writeLean(Packet& p,double cm){
    const auto value=cm>=0 && cm<=11 ? std::uint32_t(cm*16+.5) : 0u;
    p.valid=(p.valid&~0xff0000u)|(value<<16);
}
// A nonzero high byte certifies consecutive live stick samples. Old
// streams keep the strict two-grip contract, even if a packet is malformed.
inline void writeHands(Packet& p,unsigned face,bool liveInput,bool rightOnly=false){
    p.valid&=~(armsValid|previewHands|0xfc00u);
    const bool primary=rightOnly&&liveInput&&(p.valid>>24)&&(p.valid&sticksValid)&&(p.valid&31)==23;
    if((p.flags&(live|desktop))!=live || (!primary&&(p.valid&31)!=31))return;
    if(primary)face&=35u;
    p.valid|=liveInput?armsValid|((face&63u)<<10):previewHands;
}
inline void writeSticks(Packet& p,float lx,float ly,float rx,float ry,std::uint8_t run=0){
    p.valid&=~(sticksValid|0xff000000u);
    const auto required=run?7u:31u;
    if((p.flags&(live|desktop))!=live || (p.valid&required)!=required)return;
    const float values[]={lx,ly,rx,ry};
    for(float axis:values)if(!(axis>=-1.f&&axis<=1.f))return;
    for(int i=0;i<4;++i)p.sticks[i]=std::int8_t(std::lround(values[i]*127.f));
    p.valid|=sticksValid|(std::uint32_t(run)<<24);
}
inline Packet pack(const Rig& r,std::uint32_t token,std::uint32_t seq,std::uint32_t seconds,
                   unsigned width,unsigned height,unsigned options){
    Packet p;
    p.seq=p.endSeq=seq;p.token=token;p.endToken=~token;p.seconds=seconds;
    if(!r.valid)return p;
    p.predictedNs=r.predictedNs;p.width=width;p.height=height;p.fov=float(r.fovDeg);
    const RigCamera* list[]={&r.head,&r.eyes[0],&r.eyes[1],&r.grips[0],&r.grips[1],&r.aims[0],&r.aims[1]};
    for(unsigned i=0;i<7;++i){
        auto& v=*list[i];
        if(!v.valid)continue;
        p.valid|=1u<<i;
        p.camera[i]={float(v.x),float(v.y),float(v.z),float(v.pitch),float(v.yaw),float(v.roll)};
    }
    if((p.valid&7)==7)p.flags=options|live;
    return p;
}
} // namespace wire
} // namespace rcvr
