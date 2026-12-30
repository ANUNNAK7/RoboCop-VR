#pragma once

// CPU geometry only. Keep the untrimmed UE projection for the vendor atlas.
// The XR display crop and late head pose are applied later by the presenter.
#include "../../host/family_optics.hpp"
#include "../stage.hpp"
#include <limits>

namespace rcvr::fg::optics {
using Model = host::FamilyOptics::Model;
inline constexpr float unknown = std::numeric_limits<float>::quiet_NaN();

struct Frame {
    host::PairInfo pair{};       // original ViewHistory entry, before presentation adjustments
    Stamp stamp{};               // engine generation + real source ordinal
    uint32_t renderedSeq{};      // full confirmed tracking sequence, not the low-byte marker
    RigCamera world[2]{};        // actual UE world cameras in cm and FRotator degrees
    float nearCm{}, farCm{};     // finite metadata required even when Config.infiniteFar is true
    float jitterPx[2][2]{{unknown,unknown},{unknown,unknown}}; // render pixels, per eye
};

enum class Status { ok, badConfig, badSource, badHistory, badPose, badLens, badMatrix };

namespace math {
struct Basis {
    Vec3 p;       // UE world XYZ, in cm
    Vec3 axis[3]; // camera view XYZ = right, up, forward
};
inline bool basis(const RigCamera& c, Basis& result) noexcept {
    if (!c.valid || !finite(Vec3{c.x,c.y,c.z}) || !finite(Vec3{c.pitch,c.yaw,c.roll})) return false;
    const auto q = detail::spin({0,0,1},detail::radians(c.yaw)) *
                   detail::spin({0,1,0},-detail::radians(c.pitch)) *
                   detail::spin({1,0,0},-detail::radians(c.roll));
    if (!finite(q) || std::abs(dot(q,q)-1.) > 1e-8) return false;
    result = {{c.x,c.y,c.z},{rotate(q,{0,1,0}), rotate(q,{0,0,1}), rotate(q,{1,0,0})}};
    return true;
}
inline bool stereo(const Basis (&s)[2]) noexcept {
    const auto delta = s[1].p - s[0].p;
    return dot(delta,s[0].axis[0]) > 0 && dot(delta,s[1].axis[0]) > 0 && length(delta) < 15.;
}

struct Matrix { double m[4][4]{}; };
inline Matrix mul(const Matrix& a, const Matrix& b) noexcept {
    Matrix c{};
    for (int i=0; i!=4; ++i) for (int j=0; j!=4; ++j)
        for (int k=0; k!=4; ++k) c.m[i][j] += a.m[i][k] * b.m[k][j];
    return c;
}
inline Matrix changeView(const Basis& from, const Basis& to) noexcept {
    Matrix a{};
    // Subtract world origins in double before narrowing. A long UE level may
    // have centimetre motion even while both cameras are kilometres from zero.
    const auto delta = from.p - to.p;
    for (int j=0; j!=3; ++j) {
        for (int i=0; i!=3; ++i) a.m[i][j] = dot(from.axis[i],to.axis[j]);
        a.m[3][j] = dot(delta,to.axis[j]);
    }
    a.m[3][3] = 1.;
    return a;
}
using Float44 = float[4][4];
inline bool inverse(const Float44& a,const Float44& b) noexcept {
    for (int i=0; i!=4; ++i) for (int j=0; j!=4; ++j) {
        double product = 0;
        for (int k=0; k!=4; ++k) product += double(a[i][k]) * b[k][j];
        if (!std::isfinite(product) || std::abs(product - (i==j ? 1. : 0.)) > 1e-3) return false;
    }
    return true;
}
inline bool store(const Matrix& a,const Matrix& b,Float44& out,Float44& inv) noexcept {
    for (int i=0; i!=4; ++i) for (int j=0; j!=4; ++j) {
        out[i][j] = float(a.m[i][j]);
        inv[i][j] = float(b.m[i][j]);
    }
    return inverse(out,inv) && inverse(inv,out);
}
inline bool store(Vec3 v, float (&xyz)[3]) noexcept {
    xyz[0]=float(v.x); xyz[1]=float(v.y); xyz[2]=float(v.z);
    return std::isfinite(xyz[0]) && std::isfinite(xyz[1]) && std::isfinite(xyz[2]);
}

struct View {
    Basis basis{};
    Matrix projection{}, inverse{};
    double sx{}, sy{};
};
inline Status views(const Frame& f, Model model, const amd::Config& cfg, View (&v)[2]) noexcept {
    if (!f.stamp.source || !f.stamp.generation || !f.renderedSeq || f.pair.seq != f.renderedSeq ||
        f.pair.predicted <= 0) return Status::badSource;
    const double n = f.nearCm, zFar = f.farCm;
    if (!(n > 0 && zFar > n && std::isfinite(zFar))) return Status::badLens;

    const unsigned w = cfg.display.width, h = cfg.display.height;
    XrRect2Di rect[2]{};
    Basis tracked[2]{}, world[2]{};
    for (int i=0; i!=2; ++i) {
        if (!basis(f.pair.camera[i],tracked[i]) || !basis(f.world[i],world[i])) return Status::badPose;
        for (const float px : f.jitterPx[i]) if (!(std::abs(px)<=1.f)) return Status::badLens;
        auto& uv = f.pair.crop[i];
        if (!(0<=uv.u0 && uv.u0<uv.u1 && uv.u1<=1 &&
              0<=uv.v0 && uv.v0<uv.v1 && uv.v1<=1)) return Status::badLens;
        rect[i] = host::cropEye(i,2*w,h,uv);
    }
    if (!stereo(tracked) || !stereo(world)) return Status::badPose;

    // FamilyOptics describes rays at integer edges of the submitted image.
    // Undo that crop to recover the centred full-eye lens sampled by Stage.
    // Do not feed OpenXR's original headset lens or its top-guard shift to FI.
    auto projected = f.pair;
    if (!host::FamilyOptics::crop(model,projected,2*w,h,rect)) return Status::badLens;
    for (int i=0; i!=2; ++i) {
        const auto& fov = projected.eyes[i].fov;
        Projection lens{};
        if (!rcvr::optics({fov.angleLeft,fov.angleRight,fov.angleUp,fov.angleDown},lens)) return Status::badLens;
        auto& eye = v[i];
        eye.basis = world[i];
        eye.sx = lens.sx * rect[i].extent.width / w;
        eye.sy = lens.sy * rect[i].extent.height / h;
        const Projection full{eye.sx,0,eye.sy,0};
        auto& p = eye.projection.m;
        if (!full.matrix(n,p)) return Status::badLens;
        if (!cfg.infiniteFar) {
            p[2][2] = n / (n-zFar);
            p[3][2] = n * zFar / (zFar-n);
        }
        auto& inv = eye.inverse.m;
        inv[0][0] = 1./eye.sx; inv[1][1] = 1./eye.sy;
        inv[2][3] = 1./p[3][2]; inv[3][2] = 1.;
        inv[3][3] = -p[2][2]/p[3][2];
    }
    return Status::ok;
}
} // namespace math

// Use only with a measured UE centre camera matching this exact stereo pair.
// The Family rig has parallel eyes. Rotate its measured per-eye baseline into
// the rendered basis instead of assuming that the local head is world space.
inline bool setRenderedHead(Frame& f, const RigCamera& head) noexcept {
    math::Basis tracked{}, actual{}, eyes[2]{};
    const RigCamera rendered = head;
    f.world[0] = f.world[1] = {};
    if (!math::basis(f.pair.head,tracked) || !math::basis(rendered,actual)) return false;
    RigCamera result[2]{};
    for (int i=0; i!=2; ++i) {
        if (!math::basis(f.pair.camera[i],eyes[i])) return false;
        Vec3 p = actual.p;
        const auto offset = eyes[i].p - tracked.p;
        for (int j=0; j!=3; ++j) {
            if (dot(eyes[i].axis[j],tracked.axis[j]) < 1.-1e-8) return false;
            p = p + actual.axis[j]*dot(offset,tracked.axis[j]);
        }
        if (!finite(p)) return false;
        result[i] = rendered;
        result[i].x=p.x; result[i].y=p.y; result[i].z=p.z;
    }
    if (!math::stereo(eyes)) return false;
    f.world[0] = result[0];
    f.world[1] = result[1];
    return true;
}

// Previous is the last rendered source, not a synthetic frame or XR prediction.
// Pass nullptr for an explicit new history. All failures invalidate both stamps.
[[nodiscard]] inline Status apply(Atlas& a, Model model, const amd::Config& cfg,
                                  const Frame& current, const Frame* previous) noexcept {
    a.cameraStamp[0] = a.cameraStamp[1] = {};
    if ((model != Model::rogueCity && model != Model::unfinishedBusiness && model != Model::unfinishedFixedY) ||
        !cfg.reversedZ || cfg.motionIncludesJitter ||
        cfg.display.width>8192 || cfg.display.height>16384 ||
        cfg.render.width<64 || cfg.render.height<64 ||
        cfg.render.width>cfg.display.width || cfg.render.height>cfg.display.height)
        return Status::badConfig;
    for (const auto& stamp : a.stamps) if (!current.stamp.matches(stamp)) return Status::badSource;
    if (a.color.desc.Width!=2*cfg.display.width || a.color.desc.Height!=cfg.display.height)
        return Status::badConfig;
    for (const auto& region : a.regions)
        if (region.width!=cfg.render.width || region.height!=cfg.render.height) return Status::badConfig;
    math::View now[2]{}, old[2]{};
    const auto status = math::views(current,model,cfg,now);
    if (status != Status::ok) return status;
    const bool reset = !previous || a.cut;
    if (!reset) {
        if (previous->stamp.generation != current.stamp.generation ||
            previous->stamp.source != current.stamp.source-1 ||
            current.pair.predicted <= previous->pair.predicted ||
            current.pair.seq == previous->pair.seq ||
            uint32_t(current.pair.seq - previous->pair.seq) >= 0x80000000u ||
            math::views(*previous,model,cfg,old) != Status::ok)
            return Status::badHistory;
    }
    nvidia::Camera out[2]{};
    for (int i=0; i!=2; ++i) {
        auto& c = out[i];
        auto& eye = now[i];
        const auto& b = eye.basis;
        if (!math::store(b.p,c.position) || !math::store(b.axis[0],c.right) ||
            !math::store(b.axis[1],c.up) || !math::store(b.axis[2],c.forward) ||
            !math::store(eye.projection,eye.inverse,c.viewToClip,c.clipToView))
            return Status::badMatrix;
        c.nearPlane=current.nearCm; c.farPlane=current.farCm;
        c.fovRadians=float(2.*std::atan(1./eye.sy));
        c.aspect=float(eye.sy/eye.sx);
        c.jitter[0]=current.jitterPx[i][0]; c.jitter[1]=current.jitterPx[i][1];
        if (reset) {
            for (int k=0;k!=4;++k) c.clipToPrevious[k][k] = c.previousToClip[k][k] = 1.f;
        } else {
            auto& prev = old[i];
            auto toPrev = math::mul(math::mul(eye.inverse, math::changeView(b,prev.basis)),prev.projection);
            auto fromPrev = math::mul(math::mul(prev.inverse, math::changeView(prev.basis,b)),eye.projection);
            if (!math::store(toPrev,fromPrev,c.clipToPrevious,c.previousToClip)) return Status::badMatrix;
        }
    }
    for (int i=0; i!=2; ++i) {
        a.cameras[i] = out[i];
        a.cameraStamp[i] = current.stamp;
        std::memcpy(a.regions[i].clipToPrevious,out[i].clipToPrevious,sizeof(out[i].clipToPrevious));
    }
    a.unitsToMeters=.01f;
    a.cut=reset;
    return Status::ok;
}
} // namespace rcvr::fg::optics
