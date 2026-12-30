#pragma once
#include "../stage.hpp"

namespace rcvr::nvidia {
// Measured layouts only. Require a producer-confirmed right viewport origin.
// The gap and row padding are not part of either render extent. Never infer
// a codec from a filename or set verifiedMotion on the producer's behalf.
inline bool rawRegions(fg::Atlas& a,const amd::Config& cfg,UINT texWidth,UINT texHeight,UINT rightX) {
    const UINT w = cfg.render.width, h = cfg.render.height;
    const bool rc = texWidth == 2824 && texHeight == 1588 && w == 1409 && h == 1585 && rightX == 1412;
    const bool ub = texWidth == 4224 && texHeight == 2376 && w == 2112 && h == 2376 && rightX == 2112;
    if ((!rc && !ub) || cfg.motionIncludesJitter || !cfg.reversedZ ||
        cfg.display.width < w || cfg.display.height < h) return false;
    for (unsigned i = 0; i != 2; ++i) {
        auto& p = a.regions[i];
        p.x = i ? rightX : 0;
        p.y = 0; p.width = w; p.height = h;
        p.packedUE(fg::Curve::ueSignedSquare);
        p.jitterCorrection[0] = p.jitterCorrection[1] = 0;
    }
    return true;
}
} // namespace rcvr::nvidia
