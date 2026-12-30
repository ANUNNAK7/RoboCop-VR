"""Read-only check of 768×768 desktop --pair exports. Run with LEFT.png RIGHT.png.

Assumes synchronized, rectified cameras, 64 mm horizontal baseline, 90° HFOV.
Exit 0 for stereo evidence, 1 for a warning or inconclusive geometry, 2 for bad input.
"""
import argparse
import json
from pathlib import Path
import re
import sys
import numpy as np

SIZE, PATCH, DX, DY = 768, 13, 84, 16
MESSAGES = {
    "stereo": "Есть согласованные смещения на разной глубине.",
    "swapped_eyes": "Знак смещения обратный. Проверьте порядок левого и правого глаза.",
    "vertical_shift": "Найден вертикальный сдвиг. Проверьте наклон камер и синхронизацию.",
    "identical": "Яркость обоих кадров совпадает во всех пикселях.",
    "shifted_2d": "Почти одинаковый сдвиг по всему кадру. Объём не подтверждён.",
    "planar_or_far": "Данные совместимы с одной плоскостью или слишком далёкой сценой.",
    "poor_texture": "Мало деталей. Нужен освещённый участок с текстурой.",
    "unreliable": "Мало однозначных совпадений. Проверьте кадры без движения и меню.",
    "inconsistent": "Нет устойчивого направления параллакса.",
}


def sums(a):
    """Patch sums indexed by the top left pixel."""
    s = np.pad(a.cumsum(0, dtype=np.float64).cumsum(1), ((1, 0), (1, 0)))
    k = PATCH
    return s[k:, k:] - s[:-k, k:] - s[k:, :-k] + s[:-k, :-k]


def descriptors(a):
    windows = np.lib.stride_tricks.sliding_window_view(a, (PATCH, PATCH))
    norm = np.sqrt(np.maximum(0, sums(a*a) - (sums(a)/PATCH)**2))
    inv = np.divide(1, norm, out=np.zeros_like(norm), where=norm >= 3*PATCH)
    return windows, inv.astype(np.float32)


def points(a, inv):
    # One corner per tile. The smaller gradient eigenvalue excludes straight edges.
    gy, gx = np.gradient(a)
    xx, yy, xy = sums(gx*gx), sums(gy*gy), sums(gx*gy)
    score = (xx + yy - np.hypot(xx-yy, 2*xy)) / (2*PATCH**2)
    score[inv == 0] = 0
    xs = np.linspace(DX+1, score.shape[1]-DX-1, 13, dtype=int)
    ys = np.linspace(DY+1, score.shape[0]-DY-1, 16, dtype=int)
    for y, stop_y in zip(ys, ys[1:]):
        for x, stop_x in zip(xs, xs[1:]):
            tile = score[y:stop_y, x:stop_x]
            i, j = np.unravel_index(tile.argmax(), tile.shape)
            if tile[i, j] >= 2:
                yield x+j, y+i


def peak(a, b, x, y):
    """Zero-mean normalized correlation, uniqueness gate, subpixel interpolation."""
    x0, y0 = max(x-DX, 0), max(y-DY, 0)
    region = np.s_[y0:y+DY+1, x0:x+DX+1]
    template = a[0][y, x]
    template = (template-template.mean()) * a[1][y, x]
    scores = np.einsum("yxij,ij->yx", b[0][region], template) * b[1][region]
    i, j = np.unravel_index(scores.argmax(), scores.shape)
    best = scores[i, j]
    if best < .80 or not (0 < i < scores.shape[0]-1 and 0 < j < scores.shape[1]-1):
        return None

    def offset(u, v):
        return .5*(v-u)/max(1e-6, 2*best-u-v)

    rx = x0+j + offset(scores[i, j-1], scores[i, j+1])
    ry = y0+i + offset(scores[i-1, j], scores[i+1, j])
    scores[max(i-2, 0):i+3, max(j-2, 0):j+3] = -1
    if best-scores.max() >= .045:
        return rx, ry, best


def analyze(left, right):
    left, right = (np.asarray(a, dtype=np.float32) for a in (left, right))
    if any(a.shape != (SIZE, SIZE) or not np.isfinite(a).all() for a in (left, right)):
        raise ValueError("Нужны два конечных массива яркости 768×768.")
    a = descriptors(left)
    candidates = list(points(left, a[1]))
    metrics = dict(candidates=len(candidates))

    def result(status):
        return dict(status=status, ok=status == "stereo", **metrics)

    if len(candidates) < 24:
        return result("poor_texture")
    if np.array_equal(left, right):
        return result("identical")
    b = descriptors(right)
    pairs = []
    for x, y in candidates:
        p = peak(a, b, x, y)
        if p is None:
            continue
        rx, ry, corr = p
        back = peak(b, a, round(rx), round(ry))
        if back and np.hypot(back[0]-x, back[1]-y) <= 1.25:
            pairs.append((x, y, x-rx, y-ry, corr))
    tiles = len({((x+PATCH//2)*4//SIZE, (y+PATCH//2)*4//SIZE) for x, y, *_ in pairs})
    metrics.update(matches=len(pairs), tiles_of_16=tiles, matched_pct=round(100*len(pairs)/len(candidates), 1))
    if len(pairs) < max(24, .20*len(candidates)) or tiles < 6:
        return result("unreliable")

    x, y, d, v, coeff = np.asarray(pairs, dtype=float).T
    low, med, high = np.percentile(d, [10, 50, 90])
    # For rectified cameras, inverse depth on one plane is affine in image coordinates.
    design = np.column_stack((x, y, np.ones_like(x)))
    fit = np.linalg.lstsq(design, d, rcond=None)[0]
    # A handful of moving props must not tilt the estimated background plane.
    initial = np.abs(d-design@fit)
    keep = initial <= np.percentile(initial, 80)
    fit = np.linalg.lstsq(design[keep], d[keep], rcond=None)[0]
    residual = np.percentile(np.abs(d-design@fit), 80)
    vertical = np.percentile(np.abs(v), 90)
    pos, neg = np.mean(d > .6), np.mean(d < -.6)
    for key, value in dict(correlation=np.median(coeff), dx_p10=low, dx_median=med,
                           dx_p90=high, plane_error_p80=residual, dy_median=np.median(v),
                           abs_dy_p90=vertical, positive_pct=pos*100, negative_pct=neg*100).items():
        metrics[key] = round(float(value), 3)
    if abs(np.median(v)) > .6 or vertical > 1.25:
        return result("vertical_shift")
    if high-low < .70:
        return result("shifted_2d")
    if high-low < 1.8 or residual < .65:
        return result("planar_or_far")
    if neg >= .55 and pos <= .10:
        return result("swapped_eyes")
    if pos < .55 or neg > .10:
        return result("inconsistent")
    metrics["estimated_depth_m"] = round((SIZE/2)*.064/float(med), 2)
    return result("stereo")


def read(path):
    from PIL import Image
    with Image.open(path) as im:
        if im.size != (SIZE, SIZE) or im.mode not in ("RGB", "RGBA", "L"):
            raise ValueError(f"{path.name} — нужны 768×768, RGB, RGBA или L.")
        data = np.asarray(im, dtype=np.float32)
    if data.ndim == 2:
        return data, None
    # RGB is meaningful even when the render target carries zero alpha.
    alpha = round(float(np.mean(data[:, :, 3])), 2) if data.shape[2] == 4 else None
    return data[:, :, :3] @ np.array([.299, .587, .114], np.float32), alpha


def selftest():
    # Numeric arrays only. No image files, runtime, network or game required.
    rng = np.random.default_rng(814)
    a = rng.uniform(30, 210, (SIZE, SIZE)).astype(np.float32)
    y, x = np.indices(a.shape)
    shift = np.array([3, 10, 5, 20])[(y//96) % 4]
    b = a[y, (x+shift) % SIZE]*.9 + 12
    blank = np.zeros_like(a)
    periodic = np.tile(a[:16, :16], (48, 48))
    for expected, left, right in [
        ("stereo", a, b), ("swapped_eyes", b, a), ("vertical_shift", a, np.roll(b, 4, 0)),
        ("identical", a, a), ("shifted_2d", a, np.roll(a, -8, 1)), ("poor_texture", blank, blank),
        ("planar_or_far", a, a[y, (x+3+y//48) % SIZE]),
        ("inconsistent", a, a[y, (x+shift*np.where(y < SIZE//2, 1, -1)) % SIZE]),
        ("unreliable", a, a.T), ("unreliable", periodic, np.roll(periodic, -6, 1)),
    ]:
        out = analyze(left, right)
        if out["status"] != expected:
            raise AssertionError((expected, out))
        if expected == "vertical_shift" and abs(out["dy_median"]+4) > .1:
            raise AssertionError(out)
        if expected == "shifted_2d" and abs(out["dx_median"]-8) > .1:
            raise AssertionError(out)
        print("PASS", expected)


def main():
    parser = argparse.ArgumentParser(description="Проверка двух ракурсов из desktop --pair",
        epilog="Сначала L, затем R. Нужна неподвижная сцена с деталями на разных расстояниях.")
    parser.add_argument("paths", nargs="*", type=Path, metavar="PNG")
    parser.add_argument("--selftest", action="store_true")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    if args.selftest and not args.paths:
        selftest()
        return 0
    if len(args.paths) != 2 or args.selftest:
        parser.error("Укажите левый и правый PNG или --selftest")
    names = [re.fullmatch(r"pair_(\d+)_[LR]\.png", p.name, re.I) for p in args.paths]
    if all(names) and names[0][1] != names[1][1]:
        parser.error("Кадры относятся к разным сеансам.")
    try:
        (left, al), (right, ar) = map(read, args.paths)
        out = analyze(left, right)
    except (OSError, ValueError, ImportError) as error:
        parser.error(str(error))
    out["mean_alpha_255"] = [al, ar]
    if args.json:
        print(json.dumps(out, ensure_ascii=False))
    else:
        print(out["status"], "—", MESSAGES[out["status"]])
        print("Текстурные участки", out["candidates"])
        if "matches" in out:
            print("Взаимные совпадения {matches} ({matched_pct} %), покрытие {tiles_of_16}/16 зон".format(**out))
        if "correlation" in out:
            print("Медиана корреляции {correlation}. Сдвиг xL−xR, пиксели P10/P50/P90 "
                  "{dx_p10} / {dx_median} / {dx_p90}".format(**out))
            print("Вертикаль P50 {dy_median} px, |dy| P90 {abs_dy_p90} px, "
                  "остаток от плоскости P80 {plane_error_p80} px".format(**out))
            print("Положительный сдвиг {positive_pct} %, отрицательный {negative_pct} %".format(**out))
        if out["ok"]:
            print("Ориентировочная глубина для медианного сдвига", out["estimated_depth_m"], "м")
        if al is not None or ar is not None:
            print("Средняя альфа L/R по шкале 0–255", al if al is not None else "—", ar if ar is not None else "—")
            if any(alpha is not None and alpha < 1 for alpha in (al, ar)):
                print("Альфа почти нулевая. Видимость в UMG нужно проверить отдельно.")
    return 0 if out["ok"] else 1


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        if not stream.isatty() and hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    raise SystemExit(main())
