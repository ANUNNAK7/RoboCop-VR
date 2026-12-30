#pragma once
#include "marker.hpp"

namespace host {
// A virtual plane in the director's reference frame. Camera-space units
// match rig.director (UE centimetres). No camera transforms are changed.
struct Aperture { float ray[8][4]{}; };
struct ApertureOrigin {
    uint32_t seq=0;
    RigCamera head{};
    bool resolve(const ViewHistory& history,const PairInfo& pair,int age,
                 const XrRect2Di (&rect)[2],Aperture& frame){
        if(age<0||uint32_t(age)>pair.seq)return false;
        const auto id=pair.seq-uint32_t(age);
        if(seq!=id||!head.valid){
            const auto& start=history.entries[id&255];
            // A dropped first pair is fine. A missing reference pose is not.
            if(start.seq!=id||start.predicted<=0||start.predicted>pair.predicted||!start.head.valid)return false;
            seq=id;head=start.head;
        }
        constexpr double rad=3.141592653589793/180.;
        const double co=std::cos(head.yaw*rad),si=std::sin(head.yaw*rad);
        // 0.0.49 external opening: 53 cm deep, 148:69 half width,
        // 90 degrees high. Leave optical room for IPD and tall displays.
        double width=121,height=55;
        for(int i=0;i<2;++i){
            const auto& e=pair.camera[i];
            if(!e.valid||rect[i].extent.width<=0||rect[i].extent.height<=0)return false;
            const auto& fov=pair.eyes[i].fov;
            const double l=std::tan(fov.angleLeft),r=std::tan(fov.angleRight);
            const double u=std::tan(fov.angleUp),d=std::tan(fov.angleDown);
            if(!(l<0&&r>0&&u>0&&d<0&&r-l<12&&u-d<12))return false;
            width=std::max(width,54.*std::max(-l,r)+4.);
            height=std::max(height,54.*std::max(-d,u));
            const double dx=e.x-head.x,dy=e.y-head.y;
            const double depth=53.-dx*co-dy*si;
            if(!(depth>4.&&depth<200.))return false;
            const double yaw=(e.yaw-head.yaw)*rad,p=e.pitch*rad,b=e.roll*rad;
            const double cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(p),sp=std::sin(p);
            const double cr=std::cos(b),sr=std::sin(b);
            const double f[]={cy*cp,sy*cp,sp};
            const double side[]={cy*sp*sr-sy*cr,sy*sp*sr+cy*cr,-cp*sr};
            const double up[]={-cy*sp*cr-sy*sr,-sy*sp*cr+cy*sr,cp*cr};
            const double du=(r-l)/rect[i].extent.width,dv=(d-u)/rect[i].extent.height;
            auto* out=frame.ray+i*4;
            for(int j=0;j<3;++j){
                out[1][j]=float(side[j]*du);out[2][j]=float(up[j]*dv);
                out[0][j]=float(f[j]+side[j]*(l-du*rect[i].offset.x)+up[j]*(u-dv*rect[i].offset.y));
            }
            out[3][0]=float(depth);out[3][1]=float(dy*co-dx*si);out[3][2]=float(e.z-head.z);
        }
        frame.ray[0][3]=frame.ray[4][3]=float(width);
        frame.ray[3][3]=frame.ray[7][3]=float(height);
        return true;
    }
};
}
