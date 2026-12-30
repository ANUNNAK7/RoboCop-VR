#pragma once
#include "channel.hpp"
#include "../core/avatar.hpp"
namespace host {
inline Pose jointPose(const wire::Joint& j){
    return {{j.x,j.y,j.z},{j.qx,j.qy,j.qz,j.qw}};
}
inline wire::Joint jointBlock(Pose p){
    return {float(p.p.x),float(p.p.y),float(p.p.z),float(p.q.x),float(p.q.y),float(p.q.z),float(p.q.w)};
}
inline Vec3 triple(const float* v){return {v[0],v[1],v[2]};}

struct AvatarLink {
    std::wstring path;
    Clock::time_point retry{};
    AvatarBind bind{};
    AvatarState state{};
    uint32_t generation=0;
    double height=0,reach[2]{};
    void reset(){generation=0;state={};retry={};}
    bool accept(const wire::Skeleton& src,const wire::Packet& p){
        if(std::memcmp(src.magic,"BND2",4)||src.token!=p.token||src.generation!=src.tail||
            !src.generation||src.generation>p.seq||src.generation<=generation||
            !(src.eyeHeight>=55&&src.eyeHeight<=245))return false;
        AvatarBind candidate;
        candidate.head=triple(src.base);
        candidate.feet[0]=triple(src.base+3);
        candidate.feet[1]=triple(src.base+6);
        for(int i=0;i<2;++i){
            auto& in=src.arms[i];auto& arm=candidate.arms[i];
            arm.upper=jointPose(in.joints[0]);arm.lower=jointPose(in.joints[1]);
            arm.hand=jointPose(in.joints[2]);arm.cuff=jointPose(in.joints[3]);
            arm.finger=triple(in.finger);arm.edge=triple(in.edge);
            arm.hasCuff=dot(arm.cuff.q,arm.cuff.q)>.5;
            arm.hasFinger=length(arm.finger)>.01;
        }
        if(!validAvatarBind(candidate))return false;
        bind=candidate;height=src.eyeHeight;generation=src.generation;state={};
        return true;
    }
    void poll(const wire::Packet& p){
        auto now=Clock::now();
        if(now<retry||path.empty())return;
        retry=now+std::chrono::milliseconds(generation?400:160);
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        wire::Skeleton result;DWORD n=0;
        BY_HANDLE_FILE_INFORMATION info{};
        bool ok=GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&
            !info.nFileSizeHigh&&info.nFileSizeLow==sizeof(result)&&
            ReadFile(file,&result,sizeof result,&n,nullptr)&&n==sizeof result;
        CloseHandle(file);
        if(ok&&accept(result,p))report("BODY bind");
    }
    bool write(wire::Packet& p,const Rig& rig,GestureZones& zones){
        if(!generation||!rig.head.valid){state={};return false;}
        AvatarOptions opts;
        opts.externalSpine=true;
        opts.reach[0]=reach[0];opts.reach[1]=reach[1];
        opts.lookDownClearance=13;
        const AvatarAnchor anchor{{},0,-height};
        const bool hands=rig.grips[0].valid&&rig.grips[1].valid;
        auto body=hands?solveAvatar(state,bind,rig,anchor,opts):
            solveAvatar(state,bind,restingAvatarRig(rig,bind,state,height),anchor,opts);
        if(!body.valid)return false;
        const auto root=asRigCamera(body.root);
        if(!root.valid)return false;
        auto& dst=p.ik;
        std::memcpy(dst.magic,"IK02",4);
        wire::writeLean(p,body.leanCm);
        dst.seq=dst.tail=p.seq;dst.generation=generation;
        dst.x=float(root.x);dst.y=float(root.y);dst.z=float(root.z);dst.yaw=float(root.yaw);
        for(int i=0;i<2;++i){
            auto& a=body.local[i];
            dst.joints[i*4]=jointBlock(a.upper);
            dst.joints[i*4+1]=jointBlock(a.lower);
            dst.joints[i*4+2]=jointBlock(a.hand);
            if(a.hasCuff)dst.joints[i*4+3]=jointBlock(a.cuff);
        }
        if(hands)zones=body.zones;
        return true;
    }
};
}
