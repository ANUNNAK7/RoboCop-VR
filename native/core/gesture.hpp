#pragma once

#include "rig.hpp"

// Host-independent gesture detection. Produces observations only. The game
// owns inventory, permission to act, controller input routing and animation.
namespace rcvr {

struct GestureZones {
    // Closed slot and travel from the two games' bind poses. In body axes,
    // xy follows the head, z stays relative to recentered standing eye level
    // (the untracked floor reference), even when the head bends down.
    Vec3 hipClosed{-9.70,17.76,-76.93};
    Vec3 hipTravel{9,12.53,3};
    bool fixedYaw=false;
    double bodyYawDeg=0;
};

struct GestureState {
    std::int64_t predictedNs=0, gripNs=0;
    Vec3 head{},hand{};
    double bodyYawDeg=0, hipPhase=0;
    bool gripDown=false, triggerDown=false, shoulderUsed=false;
    bool hipNear=false, hipOpen=false, hipUsed=false, hipMask=false;
};

struct Gestures {
    bool valid=false, shoulderNear=false, shoulderDraw=false;
    bool hipNear=false, hipOpen=false, hipPressed=false, hipDraw=false, triggerConsumed=false;
    double hipAmount=0, bodyYawDeg=0;
    Vec3 shoulder{},hipCenter{},hipSlot{};
};

namespace detail {
inline double dist2(Vec3 a,Vec3 b) noexcept {
    const Vec3 v=a-b;
    return dot(v,v);
}

// shoulder.lua. A short vertical segment also covers an overhand reach.
// The outer boundary makes re-arming independent of grip jitter.
inline void shoulderZone(GestureState& state,Gestures& out,Vec3 local,bool edge) noexcept {
    const double x=local.x+15,y=local.y-21;
    const double z=local.z< -10 ? -local.z-10 : local.z> -5 ? local.z+5 : 0;
    const double d=x*x+y*y+z*z;
    out.shoulderNear=d<=35*35 && local.x<=-3 && local.y>=6 && local.z>=-31 &&
        (local.y>=16 || local.x<=-10 || (local.z>=12 && local.x<=0));
    if (state.shoulderUsed) {
        if (d>=42*42 || local.x>=15 || local.y<=0 || local.z<=-39)
            state.shoulderUsed=false;
    } else if (out.shoulderNear && edge) {
        state.shoulderUsed=true;
        out.shoulderDraw=true;
    }
}
} // namespace detail

// Use the SAME action sample as the rig. Call on blocked frames too, with
// gameplay=false for menu, cut, lost focus or disabled interactions. Assign
// state={} on recenter, scene or pawn change. Draws are one-frame pulses.
inline Gestures stepGestures(GestureState& state,const Rig& rig,double rightSqueeze,
                             double rightTrigger,bool gameplay,GestureZones zones={}) noexcept {
    using namespace detail;
    const auto& h=rig.head;
    const auto& r=rig.grips[1];
    const Vec3 head{h.x,h.y,h.z},hand{r.x,r.y,r.z};
    const auto now=rig.predictedNs;
    if (!gameplay || !rig.valid || !h.valid || !r.valid || now<=0 ||
        !finite(head) || !finite(hand) || !finite(zones.hipClosed) || !finite(zones.hipTravel) ||
        !std::isfinite(h.pitch) || !std::isfinite(h.yaw) ||
        (zones.fixedYaw && !std::isfinite(zones.bodyYawDeg)) ||
        !(rightSqueeze>=0 && rightSqueeze<=1 && rightTrigger>=0 && rightTrigger<=1)) {
        state={};
        return {};
    }
    if (state.predictedNs==now) return {}; // never emit a second edge for a repeated frame
    const bool first=state.predictedNs==0;
    const std::int64_t elapsed=now-state.predictedNs;
    if (!first && (elapsed<1000000 || elapsed>55000000)) {
        state={};
        return {};
    }
    const double dt=first?0:elapsed*1.e-9;
    // Reject a discontinuity before evaluating ANY edge. A large hand warp
    // is not a draw, even when the grip happens to engage on this frame.
    const double limit=clamp(1400*dt,45,100);
    if (!first && (dist2(head,state.head)>=30*30 || dist2(hand,state.hand)>=limit*limit)) {
        state={};
        return {};
    }

    Gestures out;
    if (zones.fixedYaw) state.bodyYawDeg=wrap(zones.bodyYawDeg);
    else if (first) state.bodyYawDeg=wrap(h.yaw);
    else if (std::abs(h.pitch)<77.75)
        state.bodyYawDeg=followBodyYaw(state.bodyYawDeg,h.yaw,0,dt);
    const Quat body=yawAnchor({},state.bodyYawDeg).q;
    const Vec3 local=rotate(conjugate(body),hand-head);
    out.bodyYawDeg=state.bodyYawDeg;
    out.shoulder=head+rotate(body,{-15,21,-10});
    const Vec3 closed=Vec3{head.x,head.y,0}+rotate(body,zones.hipClosed);
    const Vec3 travel=rotate(body,zones.hipTravel);
    out.hipCenter=closed+travel*.5;

    // Digital right Grip in Lua becomes an analogue squeeze with hysteresis.
    // The trigger threshold matches the existing 24/255 Quest routing.
    const bool grip=rightSqueeze>=(state.gripDown?.35:.65);
    const bool trigger=rightTrigger>24./255;
    const bool gripEdge=!first && grip && !state.gripDown;
    const bool triggerEdge=!first && trigger && !state.triggerDown;

    // holster.lua / controls.lua: use a fixed centre, never the moving slot.
    const double radius=state.hipNear?27:20;
    state.hipNear=dist2(hand,out.hipCenter)<radius*radius;
    if (!trigger) state.hipMask=false;
    if (!state.hipNear) {
        state.hipOpen=state.hipUsed=false;
        state.gripNs=0;
    } else if (triggerEdge && !state.hipOpen) {
        state.hipOpen=state.hipMask=out.hipPressed=true;
    }
    out.hipNear=state.hipNear;
    out.hipOpen=state.hipOpen;
    out.triggerConsumed=state.hipMask;
    state.hipPhase=clamp(state.hipPhase+dt*(state.hipOpen?5:-4),0,1);
    const double phase=state.hipPhase;
    out.hipAmount=phase*phase*(3-2*phase);
    out.hipSlot=closed+travel*out.hipAmount;

    // equipment.lua / prop.lua. Allow trigger + grip together as the tray
    // starts to open. Only a fresh grip during this visit may be buffered.
    if (gripEdge && state.hipNear) state.gripNs=now;
    if (!grip || (state.gripNs && now-state.gripNs>=105000000)) state.gripNs=0;
    if (state.hipOpen && !state.hipUsed && state.gripNs && out.hipAmount>=.12 &&
        dist2(hand,out.hipSlot)<=16*16) {
        state.hipUsed=out.hipDraw=true;
        state.gripNs=0;
    }
    shoulderZone(state,out,local,gripEdge && !state.hipNear);
    state.predictedNs=now;
    state.head=head;
    state.hand=hand;
    state.gripDown=grip;
    state.triggerDown=trigger;
    out.valid=true;
    return out;
}
} // namespace rcvr
