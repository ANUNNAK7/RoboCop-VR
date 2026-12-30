#pragma once

#include "rig.hpp"
#include "arms.hpp"
#include "gesture.hpp"

// Detached visual rig. A game adapter reads each bind pose once, then
// supplies only the same tracking sample and anchor used for the cameras.
// Bone arrays use index 0 for left and 1 for right throughout.
namespace rcvr {

struct AvatarLeg {
    Pose thigh{},calf{},foot{};
    bool valid=false;
};
struct AvatarBind {
    Vec3 head{},feet[2]{};
    ArmRig arms[2]{};
    Pose spine[3]{};
    bool hasSpine[3]{};
    AvatarLeg legs[2]{};
    // Optional authored holster after applying standing trim, mesh cm.
    Vec3 hipClosed{},hipTravel{};
    bool hasHip=false;
};
struct AvatarAnchor {
    Vec3 cameraCm{};                  // untracked UE camera, absolute
    double yawDeg=0, floorZ=0;        // world heading and absolute floor
    Vec3 pawn{};                      // optional independent walking input
    bool hasPawn=false;
};
struct AvatarOptions {
    bool active=true,follow=true;
    // Game-thread adapter owns its spine joints and consumes leanCm directly.
    bool externalSpine=false;
    double reach[2]{};
    bool supporting[2]{};
    Pose supportPalm[2]{};            // optional support pad, world cm
    std::uint64_t generation=0;        // change on pawn/rig/recenter
    double lookDownClearance=0;        // cm behind the eye at full nod
};
struct AvatarWalk {
    double phase=.25,forward=0,side=0,rise=0,lift=0,stance=.5,yaw=0;
    bool moving=false;
    Pose thighDelta{};
};
struct AvatarState {
    std::int64_t predictedNs=0;
    std::uint64_t generation=0;
    double yawDeg=0,anchorYaw=0,leanCm=0;
    Vec3 pawn{},eye{},palms[2]{};
    bool hasPawn=false;
    ArmPose prior[2]{};
    AvatarWalk walk{};
};
struct AvatarArm {
    Pose upper{},lower{},hand{},cuff{};
    bool valid=false,hasCuff=false;
};
struct AvatarPose {
    Pose root{},head{};                // component-to-world and HMD
    AvatarArm arms[2]{};              // world
    ArmPose local[2]{};                // mesh component
    Vec3 spineShift{};                // mesh, weights .20/.60/1
    Pose spine[3]{},localSpine[3]{};
    bool hasSpine[3]{};
    AvatarLeg legs[2]{},localLegs[2]{};
    Vec3 shoulder[2]{};               // world backpack zones
    GestureZones zones{};             // for stepGestures with the SAME Rig
    double yawDeg=0,leanCm=0;
    std::int64_t predictedNs=0;
    bool valid=false,moving=false;
};

// Visual fallback only. Quest can lose sight of a controller when it is
// hanging next to the hip. The source rig, aim rays, action validity bits
// and gestures must all keep reporting the actual tracking state.
inline Rig restingAvatarRig(const Rig& source,const AvatarBind& bind,
                            const AvatarState& state,double eyeHeight) noexcept {
    Rig visual=source;
    const double yaw=state.predictedNs?state.yawDeg:
        (std::abs(source.head.pitch)>77?0:source.head.yaw);
    const auto body=yawAnchor({source.head.x,source.head.y,0},yaw);
    const double floor=-eyeHeight-std::fmin(bind.feet[0].z,bind.feet[1].z)+8;
    const double halfWidth=.5*length(bind.arms[1].upper.p-bind.arms[0].upper.p);
    for (int i=0;i<2;++i) {
        if (source.grips[i].valid) continue;
        const auto& arm=bind.arms[i];
        const double reach=length(arm.upper.p-arm.lower.p)+length(arm.lower.p-arm.hand.p);
        const Vec3 local{-7,(i?1.:-1.)*(halfWidth+7),floor+arm.upper.p.z-.92*reach-4};
        const Vec3 hand=body.p+rotate(body.q,local);
        visual.grips[i]={hand.x,hand.y,hand.z,-76,yaw,0,true};
    }
    return visual;
}

inline bool validAvatarBind(const AvatarBind& bind) noexcept {
    if (!finite(bind.head) || !finite(bind.feet[0]) || !finite(bind.feet[1])) return false;
    const double height=bind.head.z-std::fmin(bind.feet[0].z,bind.feet[1].z)+8;
    const Vec3 lateral=bind.arms[1].upper.p-bind.arms[0].upper.p;
    const double width=length(lateral);
    if (!(width>18 && width<95 && height>90 && height<250 &&
          lateral.x*lateral.x+lateral.y*lateral.y>1)) return false;
    for (const auto& a:bind.arms) {
        if (!unitPose(a.upper) || !unitPose(a.lower) || !unitPose(a.hand) ||
            (a.hasCuff && !unitPose(a.cuff)) || (a.hasFinger && !finite(a.finger)) ||
            !finite(a.edge)) return false;
        const double x=length(a.lower.p-a.upper.p),y=length(a.hand.p-a.lower.p);
        if (!(x>1 && y>1 && x+y>30 && x+y<120)) return false;
    }
    for (int i=0;i<3;++i) if (bind.hasSpine[i] && !unitPose(bind.spine[i])) return false;
    return !bind.hasHip || (finite(bind.hipClosed) && finite(bind.hipTravel));
}

namespace detail {
inline bool fromCamera(const RigCamera& c,Pose& out) noexcept {
    if (!c.valid || !(std::abs(c.pitch)<=90.01 && std::abs(c.yaw)<=180.01 &&
                      std::abs(c.roll)<=180.01)) return false;
    out.p={c.x,c.y,c.z};
    if (!finite(out.p)) return false;
    out.q=spin({0,0,1},radians(c.yaw))*spin({0,1,0},-radians(c.pitch))*
          spin({1,0,0},-radians(c.roll));
    return true;
}

struct WalkLeg {
    Vec3 upper{},lower{},pole{};
    double a=0,b=0,total=0,soft=0;
};
inline bool walkLeg(const AvatarLeg& leg,Vec3 front,WalkLeg& link) noexcept {
    if (!leg.valid || !unitPose(leg.thigh) || !unitPose(leg.calf) || !unitPose(leg.foot)) return false;
    const Vec3 upper=leg.calf.p-leg.thigh.p,lower=leg.foot.p-leg.calf.p;
    if (!direction(upper,link.upper,link.a) || !direction(lower,link.lower,link.b) ||
        !(link.a>20 && link.a<75 && link.b>20 && link.b<75 && upper.z< -10 && lower.z< -10))
        return false;
    const Vec3 axis=(upper+lower)*(1/length(upper+lower));
    double bend=0;
    if (!direction(upper-axis*dot(upper,axis),link.pole,bend) || dot(link.pole,front)<.3)
        link.pole=front;
    link.total=link.a+link.b;
    const double reserve=clamp(bend*.8,0,3);
    link.soft=4*reserve*reserve;
    return true;
}

inline bool stride(AvatarWalk& walk,AvatarLeg& out,const AvatarLeg& leg,const WalkLeg& link,
                   Vec3 front,Vec3 right,double span,double width,int i) noexcept {
    double phase=walk.phase+.5*i;
    if (phase>=1) phase-=1;
    double offset=1-2*phase/walk.stance,lift=0;
    if (phase>walk.stance) {
        const double u=(phase-walk.stance)/(1-walk.stance),s=smooth(u);
        const double tangent=2*(1-walk.stance)/walk.stance,arc=std::sin(pi*u);
        offset=-1+2*s-tangent*(u-s)/(1+18*u*(1-u));
        lift=walk.rise*arc*arc;
    }
    if (lift>walk.lift) walk.lift=lift;
    const double spread=std::fmax(0.,std::abs(walk.side)*1.15-width*.30);
    const double f=walk.forward*offset,side=walk.side*offset+(i?spread:-spread);
    const double angle=-.13*f/(span*.5);
    const Vec3 ankle=leg.foot.p+front*f+right*side+Vec3{0,0,lift+std::abs(std::sin(angle))*(angle>0?18:7)};
    const Vec3 hip=leg.thigh.p,reach=ankle-hip;
    const double ratio=std::fmax(1.,std::sqrt(dot(reach,reach)+link.soft)/link.total);
    const auto knee=armIK(hip,ankle,link.pole,link.a*ratio,link.b*ratio);
    Vec3 upper,lower;
    Quat thigh,calf;
    if (!knee.valid || !direction(knee.elbow-hip,upper) || !direction(ankle-knee.elbow,lower) ||
        !turn({},link.upper,upper,thigh) || !turn({},link.lower,lower,calf)) return false;
    out={{hip,thigh*leg.thigh.q},{knee.elbow,calf*leg.calf.q},
         {ankle,spin(right,angle)*leg.foot.q},true};
    if (i) walk.thighDelta={hip-rotate(thigh,hip),thigh};
    return true;
}

// gait.lua: only the pawn's displacement may advance the feet. A host
// without it still receives calibrated arms and an unanimated standing pose.
inline void avatarWalk(AvatarWalk& walk,AvatarPose& out,const AvatarBind& bind,
                       Vec3 right,Vec3 delta,double dt,double rotation,bool active) noexcept {
    if (!bind.legs[0].valid || !bind.legs[1].valid ||
        !direction({right.x,right.y,0},right)) {walk={};return;}
    const Vec3 front{right.y,-right.x,0};
    WalkLeg legs[2];
    const double width=dot(bind.legs[1].foot.p-bind.legs[0].foot.p,right);
    if (!(width>10) || !walkLeg(bind.legs[0],front,legs[0]) ||
        !walkLeg(bind.legs[1],front,legs[1])) {walk={};return;}
    const double span=std::fmin(legs[0].total,legs[1].total)*.54;
    const double d=std::sqrt(delta.x*delta.x+delta.y*delta.y),speed=d/dt;
    if (!active || dt>.075 || std::abs(delta.z)>=20 || d>=42 || speed>850 ||
        (walk.moving && std::abs(wrap(rotation-walk.yaw))>=30)) walk={};
    else {
        double advance=0,side=0,rise=0,stance=walk.stance;
        if (speed>8) {
            const Vec3 local=rotate(conjugate(out.root.q),delta)*(1/d);
            const double lateral=dot(local,right);
            const double step=std::fmin(span,std::fmin(21+.2*speed,
                std::fmin(width,32.)/std::fmax(.01,std::abs(lateral))));
            const double strength=clamp((speed-8)/42,0,1),radius=step*.5*strength;
            advance=radius*dot(local,front);
            side=radius*lateral;
            rise=std::fmin(11.,4+speed*.027)*strength;
            stance=clamp(1.675*step/speed,.25,.5);
            walk.phase+=.5*std::fmin(3.35*dt,d/step);
            if (walk.phase>=1) walk.phase-=1;
            walk.moving=true;
        }
        walk.yaw=rotation;
        const double w=1-std::exp(-dt*(rise>0?15:24));
        walk.forward+=(advance-walk.forward)*w;
        walk.side+=(side-walk.side)*w;
        walk.rise+=(rise-walk.rise)*w;
        walk.stance+=(stance-walk.stance)*w;
        if (rise==0 && walk.rise<.09) walk={};
    }
    walk.lift=0;
    for (int i=0;i<2;++i) {
        auto& leg=out.localLegs[i];
        leg=bind.legs[i];
        if (walk.moving && !stride(walk,leg,bind.legs[i],legs[i],front,right,span,width,i)) {
            out.localLegs[0]=out.localLegs[1]=out.legs[0]=out.legs[1]={};
            walk={};return;
        }
        out.legs[i]={compose(out.root,leg.thigh),compose(out.root,leg.calf),compose(out.root,leg.foot),true};
    }
    out.moving=walk.moving;
}

inline void avatarZones(AvatarPose& out,const AvatarBind& bind,const AvatarAnchor& a,
                        const AvatarWalk& walk,Quat body) noexcept {
    auto& zones=out.zones;
    zones.fixedYaw=true;
    zones.bodyYawDeg=wrap(out.yawDeg-a.yawDeg);
    const Vec3 base{out.head.p.x,out.head.p.y,a.cameraCm.z};
    // The existing stationary gesture calibration is referenced to an
    // upright eye. Keep the slot at floor height through a headset crouch.
    // When no slot bone was supplied, the gesture's standing reference
    // follows the measured mesh height plus its nominal 10 cm eye offset.
    const double height=bind.head.z-std::fmin(bind.feet[0].z,bind.feet[1].z)+8;
    zones.hipClosed.z+=height+10-(a.cameraCm.z-a.floorZ);
    if (!bind.hasHip && !walk.moving) return;
    const Quat inv=conjugate(out.root.q);
    Vec3 closed=bind.hasHip?bind.hipClosed:
        rotate(inv,base+rotate(body,zones.hipClosed)-out.root.p);
    Vec3 travel=bind.hasHip?bind.hipTravel:rotate(inv*body,zones.hipTravel);
    if (walk.moving) {
        closed=walk.thighDelta.p+rotate(walk.thighDelta.q,closed);
        travel=rotate(walk.thighDelta.q,travel);
    }
    const Quat toBody=conjugate(body);
    zones.hipClosed=rotate(toBody,out.root.p+rotate(out.root.q,closed)-base);
    zones.hipTravel=rotate(toBody*out.root.q,travel);
}
} // namespace detail

// In a host with no current game translation use {{},0,-eyeHeightCm}.
// The adapter can compose root with the current UE yaw/position and write
// local[i] directly. Never apply the camera transform to those bones again.
inline AvatarPose solveAvatar(AvatarState& state,const AvatarBind& bind,const Rig& rig,
                              const AvatarAnchor& anchor,const AvatarOptions& opts={}) noexcept {
    using namespace detail;
    const auto invalid=[&]() noexcept {state={};return AvatarPose{};};
    const double eyeHeight=anchor.cameraCm.z-anchor.floorZ;
    if (!opts.active || !rig.valid || rig.predictedNs<=0 || !validAvatarBind(bind) ||
        !finite(anchor.cameraCm) || !std::isfinite(anchor.yawDeg) ||
        !(eyeHeight>20 && eyeHeight<260) || (anchor.hasPawn && !finite(anchor.pawn)))
        return invalid();
    const Pose base=yawAnchor(anchor.cameraCm,wrap(anchor.yawDeg));
    Pose head,palms[2];
    if (!fromCamera(rig.head,head)) return invalid();
    head=compose(base,head);
    if (!unitPose(head) || (anchor.hasPawn && length(head.p-anchor.pawn)>240)) return invalid();
    for (int i=0;i<2;++i) {
        if (!fromCamera(rig.grips[i],palms[i]) ||
            (opts.supporting[i] && !unitPose(opts.supportPalm[i]))) return invalid();
        palms[i]=compose(base,palms[i]);
        if (!(length(palms[i].p-head.p)<240)) return invalid();
    }
    if (opts.generation!=state.generation) state={};
    if (state.predictedNs && rig.predictedNs<=state.predictedNs) return {};
    const auto elapsed=rig.predictedNs-state.predictedNs;
    const bool continuous=state.predictedNs>0 && elapsed>=1000000 && elapsed<=120000000 &&
        length(head.p-state.eye)<100 && length(palms[0].p-state.palms[0])<100 &&
        length(palms[1].p-state.palms[1])<100;
    if (!continuous) state={};
    const double dt=continuous?elapsed*1.e-9:1./90;
    const Vec3 forward=rotate(head.q,{1,0,0});
    const bool vertical=forward.x*forward.x+forward.y*forward.y<.045;
    const double baseYaw=wrap(anchor.yawDeg);
    const double baseDelta=wrap(baseYaw-state.anchorYaw);
    const double view=wrap(baseYaw+rig.head.yaw);
    AvatarPose out;
    out.head=head;
    out.yawDeg=!continuous?(vertical?baseYaw:view):
        followBodyYaw(state.yawDeg,vertical?state.yawDeg+baseDelta:view,baseDelta,dt);
    Vec3 right;
    if (!unit(bind.arms[1].upper.p-bind.arms[0].upper.p,right)) return invalid();
    const double offset=degrees(std::atan2(-right.x,right.y));
    const double rotation=wrap(out.yawDeg-offset);
    const Quat body=spin({0,0,1},radians(out.yawDeg));
    out.root.q=spin({0,0,1},radians(rotation));
    // The HMD rotates at the eye. At a steep nod the breastplate can
    // occlude even the leading foot. Ease the visual rig back together
    // with its thigh slot before solving wrists. Never move the camera.
    const double nod=smooth(clamp((-forward.z-.57)/.40,0,1));
    const double backCm=13+clamp(opts.lookDownClearance,0,16)*nod;
    const Vec3 pivot=rotate(out.root.q,bind.head),back=rotate(body,{backCm,0,0});
    out.root.p={head.p.x-pivot.x-back.x,head.p.y-pivot.y-back.y,
                anchor.floorZ-std::fmin(bind.feet[0].z,bind.feet[1].z)+8};
    if (!unitPose(out.root)) return invalid();

    // body.lua clearView: withdraw chest and IK origins together, leaving
    // the foot plane and thigh slot fixed. Everything starts at bind pose.
    const bool chest=opts.externalSpine || bind.hasSpine[0] || bind.hasSpine[1] || bind.hasSpine[2];
    const double goal=chest?11*smooth(clamp((-forward.z-.46)/.46,0,1)):0;
    double lean=state.leanCm+(goal-state.leanCm)*clamp(dt*16,0,1);
    if (std::abs(goal-lean)<.025) lean=goal;
    if (std::abs(lean-state.leanCm)<.002) lean=state.leanCm;
    if (!chest) lean=0;
    out.leanCm=lean;
    out.spineShift={-right.y*lean,right.x*lean,0};
    constexpr double weight[]={.20,.60,1};
    for (int i=0;i<3;++i) if (bind.hasSpine[i]) {
        out.localSpine[i]={bind.spine[i].p+out.spineShift*weight[i],bind.spine[i].q};
        out.spine[i]=compose(out.root,out.localSpine[i]);
        out.hasSpine[i]=true;
    }

    for (int i=0;i<2;++i) {
        auto a=bind.arms[i];
        a.right=right;
        a.upper.p=a.upper.p+out.spineShift;
        a.lower.p=a.lower.p+out.spineShift;
        a.hand.p=a.hand.p+out.spineShift;
        if (a.hasFinger) a.finger=a.finger+out.spineShift;
        if (a.hasCuff) a.cuff.p=a.cuff.p+out.spineShift;
        const Pose palm=opts.supporting[i]?opts.supportPalm[i]:palms[i];
        ArmTarget target=armTarget(palm,out.root,i==0,dt);
        target.follow=opts.follow;
        target.reach=opts.reach[i];
        target.support=opts.supporting[i];
        if (target.support) target.offset=rotate(conjugate(out.root.q),palms[i].p-palm.p);
        auto& local=out.local[i];
        local=solveArm(a,target,&state.prior[i]);
        if (!local.valid || (a.hasCuff && !local.hasCuff)) return invalid();
        auto& world=out.arms[i];
        world.upper=compose(out.root,local.upper);
        world.lower=compose(out.root,local.lower);
        world.hand=compose(out.root,local.hand);
        if (local.hasCuff) world.cuff=compose(out.root,local.cuff);
        world.hasCuff=local.hasCuff;
        world.valid=true;
        out.shoulder[i]=head.p+rotate(body,{-15,i?21.:-21.,-10});
    }
    avatarWalk(state.walk,out,bind,right,anchor.pawn-state.pawn,dt,rotation,
               continuous && anchor.hasPawn && state.hasPawn);
    avatarZones(out,bind,anchor,state.walk,body);
    state.predictedNs=out.predictedNs=rig.predictedNs;
    state.generation=opts.generation;
    state.yawDeg=out.yawDeg;
    state.anchorYaw=baseYaw;
    state.leanCm=lean;
    state.pawn=anchor.pawn;
    state.hasPawn=anchor.hasPawn;
    state.eye=head.p;
    for (int i=0;i<2;++i) {
        state.palms[i]=palms[i].p;
        state.prior[i]=out.local[i];
    }
    out.valid=true;
    return out;
}
} // namespace rcvr
