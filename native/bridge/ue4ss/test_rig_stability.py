"""Compare two steady, single-eye RCVR_QA_STATIC runs. No frames are modified.

python -B native/bridge/ue4ss/test_rig_stability.py .qa/native11/spatial17 .qa/native11/temporal17
Optional --rect x y width height in delivered eye pixels. Without args run self-tests.
Inputs must cover the same fixed scene, pose, illumination and size, without HUD motion.
Metrics are in 8-bit display luma codes, not physical luminance or optical resolution.
"""
from pathlib import Path
import argparse
import json
import re
import sys
import unittest

import numpy as np
from PIL import Image


def sequence(folder, rect):
    frames = []
    size = None
    ids = sorted((int(m.group(1)), path) for path in Path(folder).glob("still*.bmp")
                 if (m := re.fullmatch(r"still([0-9]+)\.bmp", path.name)))
    if not 4 <= len(ids) <= 64:
        raise ValueError(f"{folder} requires 4 to 64 stillNN.bmp frames")
    if any(n != ids[0][0] + i for i, (n, _) in enumerate(ids)):
        raise ValueError(f"{folder} has missing or repeated frame numbers")
    for _, path in ids:
        with Image.open(path) as image:
            if size is None:
                size = image.size
                w, h = size
                if rect is None:
                    # Prefer upper walls and ceiling to the moving hands, HUD and reticle.
                    rect = (w // 8, h // 8, (w * 3) // 4, h // 3)
                x, y, cw, ch = rect
                if min(x, y) < 0 or min(cw, ch) < 16 or x + cw > w or y + ch > h:
                    raise ValueError(f"Bad measurement rectangle {rect} for {size}")
                if cw * ch * len(ids) > 54000000:
                    raise ValueError("Select a smaller measurement rectangle")
            if image.size != size:
                raise ValueError(f"Frame size changed during {folder}")
            data = np.asarray(image.crop((x, y, x + cw, y + ch)).convert("RGB"), np.float32)
            frames.append(data[..., 0] * .2126 + data[..., 1] * .7152 + data[..., 2] * .0722)
    return np.stack(frames, axis=0), size, rect


def gradient(image):
    return np.hypot(image[:-1, 1:] - image[:-1, :-1], image[1:, :-1] - image[:-1, :-1])


def cosine(a, b):
    energy = float(np.sum(a * a, dtype=np.float64) * np.sum(b * b, dtype=np.float64))
    return float(np.sum(a * b, dtype=np.float64) / energy**.5) if energy > 0 else 0.


def report(before, after):
    """Use one common mask of visible, low-gradient surfaces and a separate edge mask."""
    if before.shape[1:] != after.shape[1:]:
        raise ValueError("Different capture regions")
    a, b = before.mean(axis=0), after.mean(axis=0)
    ga, gb = gradient(a), gradient(b)
    flat = (ga < 3.) & (gb < 3.)
    flat &= (a[:-1, :-1] > 16) & (b[:-1, :-1] > 16)
    flat &= (a[:-1, :-1] < 235) & (b[:-1, :-1] < 235)
    # Reject boundaries along either side of an edge, including thin lines.
    flat[1:, :] &= (ga[:-1, :] < 3.) & (gb[:-1, :] < 3.)
    flat[:, 1:] &= (ga[:, :-1] < 3.) & (gb[:, :-1] < 3.)
    edges = (ga + gb) * .5 >= 14
    count, lines = int(flat.sum()), int(edges.sum())
    if count < 256:
        raise ValueError("Too few unsaturated flat pixels. Select a wider region.")
    problems = []
    alignment = cosine(ga, gb)
    if lines < 32:
        problems.append("insufficient_edges")
    elif alignment < .85:
        problems.append("different_view_or_edges")
    if abs(float(a.mean() - b.mean())) > 6:
        problems.append("different_exposure")

    def measure(frames, g, label):
        values = frames[:, :-1, :-1][:, flat]
        light = values.mean(axis=1, keepdims=True)
        values -= light   # report the common exposure drift separately
        temporal = float(np.sqrt(np.var(values, axis=0, ddof=1).mean()))
        delta = np.diff(values, axis=0)
        flicker = float(np.sqrt(np.mean(delta * delta)))
        drift = float(np.ptp(light))
        if drift > 4:
            problems.append(label + "_exposure_drift")
        repeats = sum(np.array_equal(x, y) for x, y in zip(frames, frames[1:]))
        if repeats:
            problems.append(label + "_repeated_frames")
        # A moving camera produces a different spatial gradient pattern.
        # Compare local edges only, as untextured areas mostly carry noise.
        stability = min(cosine(g[edges], gradient(x)[edges]) for x in frames) if lines else 0
        if lines >= 32 and stability < .93:
            problems.append(label + "_unstable_edges")
        return {
            "frames": len(frames), "adjacent_repeats": repeats,
            "flat_mean": float(light.mean()), "exposure_range": drift,
            "flat_sigma": temporal, "flat_step_rms": flicker,
            "edge_gradient": float(g[edges].mean()) if lines else None,
            "edge_cosine_min": stability,
        }

    first, second = measure(before, ga, "before"), measure(after, gb, "after")
    change = {}
    if not problems:
        for field in ("flat_sigma", "flat_step_rms", "edge_gradient"):
            x, y = first[field], second[field]
            if x:
                change[field] = 100. * (y / x - 1.)
    return {
        "comparable": not problems, "warnings": problems,
        "flat_pixels": count, "edge_pixels": lines, "registration": alignment,
        "before": first, "after": second, "change_pct": change,
    }


def compare(before, after, rect=None):
    a, size, area = sequence(before, rect)
    b, other, _ = sequence(after, area)
    if size != other:
        raise ValueError(f"Different source sizes {size} and {other}")
    return {"size": size, "rect": area, **report(a, b)}


class RigStability(unittest.TestCase):
    def setUp(self):
        image = np.full((96, 128), 82, dtype=np.float32)
        image[:, 40:70] = 176
        image[45:56, 90:115] = 220
        noise = np.random.default_rng(42).normal(0, .8, (10, *image.shape)).astype(np.float32)
        self.a, self.b = image + noise, image + noise * .5

    def test_noise_and_edge_separation(self):
        r = report(self.a, self.b)
        self.assertTrue(r["comparable"], r)
        for key in ("flat_sigma", "flat_step_rms"):
            self.assertAlmostEqual(r["change_pct"][key], -50., places=2)
        self.assertLess(abs(r["change_pct"]["edge_gradient"]), .1)

    def test_scene_change_and_duplicate_rejection(self):
        for other in (np.roll(self.b, 5, axis=2), self.b + 16,
                      np.repeat(self.b[0:1], 10, axis=0)):
            r = report(self.a, other)
            self.assertFalse(r["comparable"])
            self.assertEqual(r["change_pct"], {})

    def test_edge_softening(self):
        r = report(self.a, self.b * .82 + self.b.mean() * .18)
        self.assertTrue(r["comparable"], r)
        self.assertAlmostEqual(r["change_pct"]["edge_gradient"], -18., delta=.2)


if __name__ == "__main__":
    if len(sys.argv) == 1:
        unittest.main()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--rect", nargs=4, type=int, metavar=("X", "Y", "WIDTH", "HEIGHT"))
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.before, args.after, args.rect), indent=2, allow_nan=False))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
