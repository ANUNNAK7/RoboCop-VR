"""Cross-check live camera telemetry against stereo bounds and prior jitter.

The audit excludes GPU addresses, pose identifiers and full motion matrices.
A success here only validates the reported camera sequence, never a present.
"""
import argparse
import math
from pathlib import Path


def check(ok, item):
    if not ok:
        raise ValueError(item)


def read(file, game):
    dims = {"rc": (1409, 1585), "ub": (2112, 2376)}
    expected = {"rc": (1 / math.tan(math.radians(50)), 4 / 3), "ub": (1., 8 / 9)}
    w, h = dims[game]
    sx, aspect = expected[game]
    frames = {}
    for line in Path(file).read_text(encoding="utf-8", errors="replace").splitlines():
        if "RCVR_" not in line:
            continue
        tag, *tokens = line.split("RCVR_", 1)[1].split()
        if tag not in ("CAMERA", "VIEW", "BIND", "PASSES"):
            continue
        values = dict(t.split("=", 1) for t in tokens if "=" in t)
        f = int(values["f"])
        key = tag + values.get("eye", "")
        row = frames.setdefault(f, {})
        check(key not in row, (f, key, "duplicate"))
        row[key] = values
    check(len(frames) == 12, "incomplete capture")
    prior = [None, None]
    order = sorted(frames)
    previous = None
    differences = 0
    worst = 0.
    for index, f in enumerate(order):
        check(f == order[0] + index, (f, "skipped"))
        row = frames[f]
        check(set(row) == {"CAMERA0", "CAMERA1", "VIEW", "BIND", "PASSES"}, (f, "fields"))
        view = row["VIEW"]
        check(view["mask"] == "3" and view["coherent"] == "1" and view["dup"] == "0" and
              int(view["consecutive"]) == int(index > 0), (f, "incoherent"))
        check(row["PASSES"]["status"] == row["BIND"]["status"] == "0", (f, "passes"))
        check(row["PASSES"]["layout"] == ("1" if game == "rc" else "2"), (f, "layout"))
        ids = {int(row["BIND"][k]) for k in ("depth", "mv", "rgb")}
        check(0 not in ids and len(ids) == 3, (f, "unbound resource"))
        pair = [row["CAMERA0"], row["CAMERA1"]]
        seq = int(pair[0]["ue"])
        check(seq == int(pair[1]["ue"]) and (not index or seq == (previous + 1) % (1 << 32)), (f, "UE"))
        for eye, cam in enumerate(pair):
            x, y = map(float, cam["jitter"].split(","))
            a, b = map(float, cam["proj"].split(","))
            check(max(abs(x), abs(y)) <= 1 and math.isfinite(y), (f, eye, "jitter"))
            check(abs(a-sx) < 1e-5 and abs(b-sx*aspect) < 1e-5 and
                  abs(float(cam["near"])-.85) < 1e-5, (f, eye, "projection"))
            if index:
                u, v = map(float, cam["prev"].split(","))
                dx = abs(w*u/2-prior[eye][0])
                dy = abs(-h*v/2-prior[eye][1])
                check(dx < 1e-5 and dy < 1e-5, (f, eye, "previous jitter"))
                worst = max(worst, dx, dy)
            prior[eye] = x, y
        previous = seq
        differences += int(pair[0]["clip"] != pair[1]["clip"])
    check(differences, "no evidence of distinct stereo transforms")
    return dict(game=game, count=len(frames), first=int(frames[order[0]]["CAMERA0"]["ue"]),
                last=previous, distinct_clip_samples=differences, worst_jitter_delta_px=worst)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", choices=["rc", "ub"])
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    print(read(args.log, args.game))
