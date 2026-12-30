#pragma once

// Host-independent port of src/rcvr/pose.lua. World distances use cm.
// No process, runtime, engine or GPU objects are retained by these helpers.
#include <cmath>
#include <limits>

namespace rcvr {

struct Vec3 { double x=0, y=0, z=0; };
struct Quat { double x=0, y=0, z=0, w=1; };
struct Pose { Vec3 p; Quat q; };

constexpr Vec3 operator+(Vec3 a, Vec3 b) noexcept {return {a.x+b.x,a.y+b.y,a.z+b.z};}
constexpr Vec3 operator-(Vec3 a, Vec3 b) noexcept {return {a.x-b.x,a.y-b.y,a.z-b.z};}
constexpr Vec3 operator*(Vec3 a, double s) noexcept {return {a.x*s,a.y*s,a.z*s};}
constexpr double dot(Vec3 a, Vec3 b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z;}
constexpr double dot(Quat a, Quat b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
constexpr Quat operator*(Quat a, Quat b) noexcept {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
constexpr Quat conjugate(Quat q) noexcept {return {-q.x,-q.y,-q.z,q.w};}
constexpr Vec3 rotate(Quat q, Vec3 v) noexcept {
    const Vec3 axis{q.x,q.y,q.z};
    const Vec3 twice=cross(axis,v)*2;
    return v+twice*q.w+cross(axis,twice);
}
inline double length(Vec3 v) noexcept {return std::sqrt(dot(v,v));}
inline bool finite(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool finite(Quat q) noexcept {
    return finite(Vec3{q.x,q.y,q.z}) && std::isfinite(q.w);
}

namespace detail {
constexpr double pi=3.14159265358979323846;
constexpr double radians(double deg) noexcept {return deg*(pi/180.);}
constexpr double degrees(double rad) noexcept {return rad*(180./pi);}
constexpr double clamp(double x,double a,double b) noexcept {return x<a?a:x>b?b:x;}
inline double wrap(double yaw) noexcept {
    yaw=std::fmod(yaw,360.);
    return yaw>=180 ? yaw-360 : yaw < -180 ? yaw+360 : yaw;
}
inline bool unit(Vec3 v, Vec3& out) noexcept {
    const double n=length(v);
    if (!(n>0 && std::isfinite(n))) return false;
    out={v.x/n,v.y/n,v.z/n};
    return true;
}
inline bool normalise(Quat& q) noexcept {
    const double n=std::sqrt(dot(q,q));
    if (!(n>0 && std::isfinite(n))) return false;
    q={q.x/n,q.y/n,q.z/n,q.w/n};
    return true;
}
inline Quat spin(Vec3 axis, double radians) noexcept {
    const double s=std::sin(.5*radians);
    return {axis.x*s,axis.y*s,axis.z*s,std::cos(.5*radians)};
}
// Reject an almost parallel pole before normalising its projection.
inline bool project(Vec3 direction,Vec3 axis,Vec3& out) noexcept {
    const Vec3 v=direction-axis*dot(direction,axis);
    return dot(v,v)>.0004*dot(direction,direction) && unit(v,out);
}
} // namespace detail

// The avatar and its shoulder/hip zones share this heading. Keep short
// glances within 30 degrees free. Snap turns still move the base directly.
inline double followBodyYaw(double body,double view,double baseDelta,double dt,
                            double freeYaw=30,double speed=240) noexcept {
    using namespace detail;
    if (!std::isfinite(body) || !std::isfinite(view) || !std::isfinite(baseDelta) ||
        !std::isfinite(dt) || !(freeYaw>=0 && freeYaw<=180) || !std::isfinite(speed) || speed<0)
        return std::numeric_limits<double>::quiet_NaN();
    const double start=wrap(body)+wrap(baseDelta);
    const double d=wrap(wrap(view)-start);
    const double maxStep=speed*clamp(dt,0,.1);
    return wrap(start+clamp(d-clamp(d,-freeYaw,freeYaw),-maxStep,maxStep));
}

struct Arm {
    Vec3 elbow, wrist, axis, bend;
    double error=0;
    bool clamped=false, valid=false;
};

// Two rigid links. A zero pole means use the previous stable bend or
// gravity. Pass previous only for this arm and this tracking generation.
inline Arm armIK(Vec3 shoulder,Vec3 target,Vec3 pole,double upper,double lower,
                 const Arm* previous=nullptr,double bendStepRadians=-1) noexcept {
    using namespace detail;
    if (!finite(shoulder) || !finite(target) || !finite(pole) || !(upper>0 && lower>0))
        return {};
    const Vec3 towards=target-shoulder;
    const double d=length(towards), minReach=std::abs(upper-lower), maxReach=upper+lower;
    if (!std::isfinite(d) || !std::isfinite(maxReach*maxReach)) return {};
    const double reach=clamp(d,minReach,maxReach);
    Arm out;
    if (previous && !previous->valid) previous=nullptr;
    if (d>0) out.axis={towards.x/d,towards.y/d,towards.z/d};
    else if (!previous || !unit(previous->axis,out.axis)) out.axis={1,0,0};
    Vec3 prior;
    const bool stable=previous && project(previous->bend,out.axis,prior);
    if (!project(pole,out.axis,out.bend)) {
        if (stable) out.bend=prior;
        else if (!project({0,0,-1},out.axis,out.bend) && !project({0,1,0},out.axis,out.bend))
            return {};
    } else if (stable && bendStepRadians>=0 && std::isfinite(bendStepRadians)) {
        const Vec3 lateral=cross(out.axis,prior);
        const double c=dot(prior,out.bend), s=dot(lateral,out.bend);
        const double angle=c<0 && std::abs(s)<1e-7 ? (pole.y<0 ? -pi : pi) : std::atan2(s,c);
        if (std::abs(angle)>bendStepRadians) {
            const double step=std::copysign(bendStepRadians,angle);
            out.bend=prior*std::cos(step)+lateral*std::sin(step);
        }
    }
    double along;
    if (reach==0) along=0;
    else if (reach==maxReach) along=upper;
    else if (reach==minReach) along=upper>=lower ? upper : -upper;
    else along=.5*(reach+(upper-lower)*maxReach/reach);
    const double h2=(upper-along)*(upper+along);
    out.elbow=shoulder+out.axis*along+out.bend*std::sqrt(h2>0?h2:0);
    out.wrist=shoulder+out.axis*reach;
    out.error=std::abs(d-reach);
    out.clamped=(d!=reach);
    out.valid=finite(out.wrist) && finite(out.elbow);
    return out;
}
} // namespace rcvr
