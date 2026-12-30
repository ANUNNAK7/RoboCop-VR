"""Inspect one pitched RGBA16_UNORM velocity + D32 plane-0 pair, offline.

Accepts readout.hpp .raw files with adjacent .json, or explicit pitches in
bytes. Never chooses a motion encoding, certifies pairing, or enables FG.
"""
import argparse
import json
import math
from pathlib import Path

import numpy as np


# Observed RCVR_CANDIDATE sizes. Atlas padding is not part of either eye.
# (game, width, height) -> (eye width, eye height, right eye origin)
PRESETS = {
    ("rc", 2824, 1588): (1409, 1585, 1412),
    ("rc", 1288, 724): (641, 721, 644),
    ("ub", 4224, 2376): (2112, 2376, 2112),
    ("ub", 1536, 864): (768, 864, 768),
}
CODECS = ("linear", "gamma")
NEUTRAL = 32767
MAX_SAMPLES = 200_000
MIN_MOVING = 32
MIN_SPEED = 0.5


def geometry(game, size, rects):
    w, h = size
    if not (1 <= w <= 16384 and 1 <= h <= 16384 and w * h <= 32 * 1024**2):
        raise ValueError("atlas outside analysis bounds")
    if rects is None:
        preset = PRESETS.get((game, w, h))
        if not preset:
            raise ValueError("unrecognised atlas for game, supply confirmed --rects")
        ew, eh, right = preset
        rects = (0, 0, ew, eh, right, 0, ew, eh)
    left, right = tuple(rects[:4]), tuple(rects[4:])
    for x, y, ew, eh in (left, right):
        if min(x, y) < 0 or min(ew, eh) < 1 or x + ew > w or y + eh > h:
            raise ValueError("eye outside atlas")
    if left[1:] != right[1:] or left[0] + left[2] > right[0]:
        raise ValueError("eyes must be aligned, disjoint and ordered left to right")
    return left, right


def sidecar(path, kind):
    path = path.with_suffix(".json")
    if not path.exists():
        return {}
    if path.stat().st_size > 65536:
        raise ValueError(f"{path} oversized sidecar")
    m = json.loads(path.read_text(encoding="utf-8-sig"))
    required = ("width", "height", "pitch", "rowBytes", "pixelBytes", "channels",
                "resourceFormat", "viewFormat", "copyFormat", "plane", "subresource")
    if not isinstance(m, dict) or any(type(m.get(k)) is not int for k in required):
        raise ValueError(f"{path} bad sidecar")
    if m["plane"] != 0 or m["subresource"] != 0 or m["rowBytes"] != m["width"] * m["pixelBytes"]:
        raise ValueError(f"{path} expected plane 0 and matching rowBytes")
    if kind == "motion":
        ok = (m.get("dtype") == "<u2" and m["pixelBytes"] == 8 and m["channels"] == 4
              and m["resourceFormat"] in (9, 11) and m["viewFormat"] == 11 and m["copyFormat"] in (9, 11))
    else:
        # D3D12 places D32/S8 plane 0 as R32. An explicitly declared wider
        # footprint is read at the advertised stride, first float only.
        ok = (m.get("dtype") == "<f4" and m["pixelBytes"] in (4, 8) and m["channels"] == 1
              and m["resourceFormat"] in (19, 20, 39, 40, 41)
              and m["viewFormat"] in (20, 40, 41) and m["copyFormat"] in (19, 20, 21, 39, 40, 41))
    if not ok:
        raise ValueError(f"{path} not expected {kind} format")
    return m


def choose(value, meta, field, fallback):
    if field in meta and value is not None and meta[field] != value:
        raise ValueError(f"explicit {field} conflicts with sidecar")
    return meta.get(field, value if value is not None else fallback)


def plane(path, kind, size, pitch, step, meta):
    w, h = size
    row = w * step
    pitch = choose(pitch, meta, "pitch", row)
    if pitch < row or pitch > row + 65536 or pitch % (2 if kind == "motion" else 4):
        raise ValueError(f"invalid {kind} pitch in bytes")
    size_bytes = path.stat().st_size
    # readout.hpp writes padded rows. A bare GetCopyableFootprints capture
    # may omit only the final padding. No guessing at embedded file offsets.
    if size_bytes != pitch * h and (meta or size_bytes != pitch * (h - 1) + row):
        raise ValueError(f"{path} has {size_bytes} bytes, expected {pitch*h} for these rows")
    data = np.memmap(path, mode="r", dtype="u1")
    if kind == "motion":
        view = np.ndarray((h, w, 4), dtype="<u2", buffer=data, strides=(pitch, step, 2))
    else:
        view = np.ndarray((h, w), dtype="<f4", buffer=data, strides=(pitch, step))
    return view, {"path": str(path), "pitch": pitch, "pixelBytes": step, "metadata": meta or None}


def decode(rg, width, height, codec):
    """UE current-minus-previous NDC -> current-to-previous pixels, Y down.

    The caller filters out clear texels before decoding. UE Common.ush can
    compand both signed components separately. Neither formula is assumed
    proven for a packaged game until checked against independently tracked motion.
    """
    if codec not in CODECS:
        raise ValueError("unknown velocity codec")
    v = (rg.astype(np.float64) - NEUTRAL) / (65535.0 * 0.2495)
    if codec == "gamma":
        v *= np.abs(v) * 0.5
    return v * np.array([-0.5 * width, 0.5 * height])


def sample(mask):
    """Uniform deterministic sample in row-major order. Counts stay exact."""
    indices = np.flatnonzero(mask)
    if len(indices) > MAX_SAMPLES:
        indices = indices[((np.arange(MAX_SAMPLES) + 0.5) * len(indices) / MAX_SAMPLES).astype(np.int64)]
    return np.divmod(indices, mask.shape[1])


def percentiles(values):
    if not len(values):
        return None
    return dict(zip(("min", "p05", "p50", "p95", "p99", "max"),
                    np.percentile(values, [0, 5, 50, 95, 99, 100]).tolist()))


def motion_stats(v, x, y, w, h):
    speed = np.hypot(v[:, 0], v[:, 1])
    moving = speed >= MIN_SPEED
    selected = v[moving]
    stats = {
        "sampleCount": len(v), "speedPixels": percentiles(speed),
        "movingSamples": len(selected), "meanUnitDirection": None,
        "directionConcentration": None, "medianMovingVector": None, "medianMovingSpeed": None,
        "outOfEyeSamples": int(np.count_nonzero(
            (v[:, 0] + x < -0.5) | (v[:, 0] + x >= w - 0.5)
            | (v[:, 1] + y < -0.5) | (v[:, 1] + y >= h - 0.5))),
    }
    if len(selected):
        mean = (selected / speed[moving, None]).mean(axis=0)
        stats.update(meanUnitDirection=mean.tolist(), directionConcentration=float(np.linalg.norm(mean)),
                     medianMovingVector=np.median(selected, axis=0).tolist(),
                     medianMovingSpeed=float(np.median(speed[moving])))
    return stats


def compare(left, right):
    """Aggregate motion of the eyes. No same-pixel matching across parallax."""
    result = {"directionCosine": None, "rightOverLeftSpeed": None, "diagnostic": "too_few_moving_samples"}
    if min(left["movingSamples"], right["movingSamples"]) < MIN_MOVING:
        return result
    ratio = right["medianMovingSpeed"] / left["medianMovingSpeed"]
    result["rightOverLeftSpeed"] = ratio
    if min(left["directionConcentration"], right["directionConcentration"]) < 0.6:
        result["diagnostic"] = "mixed_directions"
        return result
    cosine = np.dot(left["meanUnitDirection"], right["meanUnitDirection"])
    cosine /= left["directionConcentration"] * right["directionConcentration"]
    result["directionCosine"] = float(np.clip(cosine, -1.0, 1.0))
    warnings = []
    if cosine < math.cos(math.radians(30)):
        warnings.append("directions_differ")
    if not (2/3 <= ratio <= 1.5):
        warnings.append("scales_differ")
    result["diagnostic"] = "+".join(warnings) if warnings else "similar_aggregate_only"
    return result


def inspect_eye(mv, z, rect):
    ox, oy, w, h = rect
    rg = mv[oy:oy+h, ox:ox+w]
    depth = z[oy:oy+h, ox:ox+w]
    r, g = rg[:, :, 0], rg[:, :, 1]
    valid_z = np.isfinite(depth) & (depth >= 0) & (depth <= 1)
    geometry_z = valid_z & (depth > 0)  # reverse depth candidate
    zero = (r == 0) & (g == 0)
    missing_one = (r == 0) ^ (g == 0)
    neutral = (r == NEUTRAL) & (g == NEUTRAL)
    # R > 0 is the Epic test. Component endpoints are suspect here, so
    # exclude them from statistics rather than inventing huge displacements.
    endpoint = (r == 65535) | (g == 65535)
    stored = (r > 0) & (g > 0) & ~endpoint
    support = stored & geometry_z
    n = np.count_nonzero
    uniform = bool(r.min() == r.max() and g.min() == g.max())
    counts = {
        "pixels": w*h, "depthInvalid": n(~valid_z), "depthZero": n(depth == 0),
        "depthPositive": n(geometry_z), "zeroRG": n(zero),
        "zeroRGWithDepthZero": n(zero & (depth == 0)),
        "zeroRGWithSurfaceDepth": n(zero & geometry_z),
        "zeroRGWithBA": n(zero & ((rg[:, :, 2] != 0) | (rg[:, :, 3] != 0))),
        "redPositive": n(r > 0), "oneZeroComponent": n(missing_one), "maxComponent": n(endpoint),
        "neutralRG": n(neutral), "encodedWithSurfaceDepth": n(support),
        "nonNeutralWithSurfaceDepth": n(support & ~neutral),
        "encodedWithDepthZero": n(stored & (depth == 0)),
    }
    if counts["depthInvalid"]:
        state = "invalid_depth"
    elif counts["zeroRG"] == w*h and counts["depthZero"] == w*h:
        state = "clear_rg_and_depth"
    elif not counts["depthPositive"]:
        state = "no_positive_depth"
    elif counts["zeroRG"] == w*h:
        state = "surfaces_without_written_motion"
    elif not counts["encodedWithSurfaceDepth"]:
        state = "no_decodable_surface_motion"
    elif not counts["nonNeutralWithSurfaceDepth"]:
        state = "neutral_codes_only_on_surfaces"
    elif uniform:
        state = "uniform_non_neutral_codes"
    else:
        state = "motion_candidates"
    zy, zx = sample(geometry_z)
    y, x = sample(support)
    codes = rg[y, x, :2]
    # Sample non-neutral candidates separately so that a small moving object
    # does not disappear among millions of intentionally stationary codes.
    my, mx = sample(support & ~neutral)
    active = rg[my, mx, :2]
    hypotheses = {}
    for codec in CODECS:
        all_speed = np.linalg.norm(decode(codes, w, h, codec), axis=1)
        hypotheses[codec] = motion_stats(decode(active, w, h, codec), mx, my, w, h)
        hypotheses[codec]["speedIncludingNeutral"] = percentiles(all_speed)
        hypotheses[codec]["samplesIncludingNeutral"] = len(codes)
    return {
        "rect": list(rect), "state": state, "counts": {k: int(v) for k, v in counts.items()},
        "positiveDepth": percentiles(depth[zy,zx]), "depthSamples": len(zy),
        "rgRange": [[int(ch.min()), int(ch.max())] for ch in (r, g)],
        "uniformRG": uniform, "uniformDepth": bool(depth.min() == depth.max()),
        "hypotheses": hypotheses,
    }


def preview(mv, z, rects, path):
    from PIL import Image, ImageDraw, ImageFont
    _, _, w, h = rects[0]
    scale = min(480/w, 420/h)
    tw, th = max(1, round(w*scale)), max(1, round(h*scale))
    box_w = max(410, tw)
    canvas = Image.new("RGB", (2*box_w+48, 4*(th+28)+86), "#10161D")
    draw = ImageDraw.Draw(canvas)
    font = ImageFont.load_default(size=15)
    draw.text((16,8), "Raw motion candidates    |    L and R in render pixels    |    unverified", font=font)
    for i, (ox, oy, _, _) in enumerate(rects):
        x0 = 16 + i*(box_w+16)
        x = ox + ((np.arange(tw)+.5)*w/tw).astype(int)
        y = oy + ((np.arange(th)+.5)*h/th).astype(int)
        rg = mv[y[:,None], x, :2]
        zz = z[y[:,None], x]
        bad = ~(np.isfinite(zz) & (zz >= 0) & (zz <= 1))
        clear = (rg == 0).all(axis=2)
        invalid = (~clear & (rg == 0).any(axis=2)) | (rg == 65535).any(axis=2)
        neutral = (rg == NEUTRAL).all(axis=2)
        surface = (~bad) & (zz > 0)
        mask = surface & ~invalid & ~clear
        grey = np.log1p(np.where(surface, zz, 0) * 100000)/math.log1p(100000)
        depth_rgb = np.repeat((255*grey).astype("u1")[:,:,None],3,axis=2)
        depth_rgb[bad] = [255,0,180]
        classes = np.zeros_like(depth_rgb)
        classes[surface & clear] = [34,88,149]
        classes[mask] = [55,243,156]
        classes[neutral & surface] = [135,142,145]
        classes[(zz == 0) & ~clear] = [205,133,40]
        classes[invalid | bad] = [255,0,180]
        panels = [("Reverse Z (log)", depth_rgb), ("RG classification", classes)]
        for codec in CODECS:
            rgb = classes.copy()
            v = decode(rg[mask],w,h,codec)
            angle = np.arctan2(v[:,1],v[:,0])
            strength = np.clip(np.log1p(np.linalg.norm(v,axis=1))/np.log1p(32), 0, 1)
            colors = .5+.5*np.cos(angle[:,None]-np.array([0,2*np.pi/3,4*np.pi/3]))
            rgb[mask] = np.rint(colors * (255*strength[:,None])).astype("u1")
            panels.append((codec + "  |  angle and speed (log, 32 px cap)",rgb))
        for row, (title, rgb) in enumerate(panels):
            y0 = 38 + row*(28+th)
            draw.text((x0,y0), ("R" if i else "L")+"   "+title, font=font)
            canvas.paste(Image.fromarray(rgb), (x0,y0+21))
    draw.text((16,canvas.height-48), "Blue = no velocity on surface   Gray = neutral   Green = non-neutral   Orange = no depth   Pink = suspect",font=font)
    draw.text((16,canvas.height-26), "Motion direction    right = red    down = green    left = cyan    up = violet    |    nearest samples",font=font)
    canvas.save(path, format="PNG")


def analyze(game, motion, depth, *, size=None, rects=None, motion_pitch=None, depth_pitch=None,
            depth_pixel_bytes=None, preview_path=None):
    motion, depth = Path(motion), Path(depth)
    if motion.resolve() == depth.resolve():
        raise ValueError("separate motion and depth raw files required")
    mm, dm = sidecar(motion, "motion"), sidecar(depth, "depth")
    candidates = [(m["width"],m["height"]) for m in (mm,dm) if m]
    if size is not None:
        candidates.append(tuple(size))
    if not candidates or len(set(candidates)) != 1:
        raise ValueError("supply --size W H matching both files, or matching JSON metadata")
    size = candidates[0]
    crops = geometry(game, size, rects)
    step = choose(depth_pixel_bytes, dm, "pixelBytes", 4)
    if step not in (4,8):
        raise ValueError("expected D32 in a 4-byte or explicit 8-byte footprint")
    mv, motion_info = plane(motion, "motion", size, motion_pitch, 8, mm)
    z, depth_info = plane(depth, "depth", size, depth_pitch, step, dm)
    eyes = [inspect_eye(mv,z,r) for r in crops]
    comparison = {codec: compare(*(eye["hypotheses"][codec] for eye in eyes)) for codec in CODECS}
    regions = [np.s_[y:y+h, x:x+w] for x,y,w,h in crops]
    same_rg = np.array_equal(mv[regions[0]][..., :2], mv[regions[1]][..., :2])
    same_depth = np.array_equal(z[regions[0]], z[regions[1]])
    if preview_path:
        preview(mv,z,crops,preview_path)
    return {
        "game": game, "size": list(size), "eyes": eyes, "comparison": comparison,
        "motion": motion_info, "depth": depth_info, "verified": False, "selectedCodec": None,
        "identicalRG": same_rg, "identicalDepth": same_depth,
        "direction": "current_to_previous_render_pixels_x_right_y_down",
        "sampleCapPerDistribution": MAX_SAMPLES, "movingThresholdPixels": MIN_SPEED,
        "diagnosticOnly": [
            "Depth zero can be far plane or clear. Zero RG on geometry needs camera reconstruction.",
            "Shared statistics cannot validate timing, codec, global sign, pose, eye order or scale.",
            "Test independently tracked object and static pan reprojection in both eyes before use.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", choices=("rc","ub"), required=True)
    parser.add_argument("--motion", type=Path, required=True)
    parser.add_argument("--depth", type=Path, required=True)
    parser.add_argument("--size", type=int, nargs=2, metavar=("WIDTH","HEIGHT"))
    parser.add_argument("--rects", type=int, nargs=8, metavar=("LX","LY","LW","LH","RX","RY","RW","RH"))
    parser.add_argument("--motion-pitch", type=int, help="bytes per row, including padding")
    parser.add_argument("--depth-pitch", type=int, help="bytes per row, including padding")
    parser.add_argument("--depth-pixel-bytes", type=int, choices=(4,8))
    parser.add_argument("--preview", type=Path, dest="preview_path")
    parser.add_argument("--report", type=Path)
    args = vars(parser.parse_args())
    report = args.pop("report")
    sources = {p.resolve() for key in ("motion","depth") for p in (args[key],args[key].with_suffix(".json"))}
    outputs = [p.resolve() for p in (report,args["preview_path"]) if p]
    if sources.intersection(outputs) or len(set(outputs)) != len(outputs):
        parser.error("output names collide with input files or each other")
    try:
        data = analyze(**args)
        payload = json.dumps(data, indent=2, allow_nan=False)
        if report:
            report.write_text(payload+"\n",encoding="utf-8")
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
