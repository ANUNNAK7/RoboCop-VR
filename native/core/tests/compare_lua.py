"""Replay deterministic OpenXR samples through the real Lua and C++ solvers.

Run from the RCVR repository root with an optional read-only recording.
Only this test needs lupa. The native headers and core_test do not.
"""
import argparse
import json
import math
from pathlib import Path
import random
import subprocess

from lupa.lua54 import LuaRuntime


ORACLE = """
UEVR_Vector3f={new=function() return {} end}
UEVR_Quaternionf=UEVR_Vector3f
local track=dofile('src/rcvr/tracking.lua')
local pose=dofile('src/rcvr/pose.lua')
local arms=dofile('src/rcvr/arms.lua')
local inputs
local tracker=track.new({
    get_hmd_index=function() return 0 end,
    get_left_controller_index=function() return 1 end,
    get_right_controller_index=function() return 2 end,
    get_pose=function(i,p,q)
        p.x,p.y,p.z,q.x,q.y,q.z,q.w=table.unpack(inputs,i*7+1,i*7+7)
    end
})
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function bone(x,y,z,axis,angle)
    local q={x=0,y=0,z=0,w=math.cos(math.rad(angle)*.5)}
    q[axis]=math.sin(math.rad(angle)*.5)
    return {p=vec(x,y,z),q=q}
end
local rigs,previous={},{}
for j=0,1 do
    local y=j==0 and -20 or 20
    rigs[j]={upper=bone(0,y,150,'z',-6),lower=bone(27,y,150,'y',5),
        hand=bone(56,y,150,'x',-3),right=vec(0,1,0),finger={p=vec(63,y,150)},
        edge=vec(0,0,5),cuff=bone(41.5,y+.8,149,'x',5)}
end
local body=0
return function(i,...)
    inputs={...}
    local eye=vec(table.unpack(inputs,22,24))
    local delta,pitch,roll=table.unpack(inputs,25,27)
    local h,l,r,yaw=tracker:read()
    local output={}
    local function put(...) for _,v in ipairs({...}) do output[#output+1]=v end end
    local function xyz(v) put(v.x,v.y,v.z) end
    local function quat(q) put(q.x,q.y,q.z,q.w) end
    local function transform(v) xyz(v.p);quat(v.q) end
    quat(tracker:view(delta))
    body=pose.follow_body_yaw(body,yaw+delta,i%167==0 and 30 or 0,1/90,30,240)
    put(yaw,tracker.down,tracker.vertical and 1 or 0,body)
    for j=0,1 do
        local side=j==0 and 'l' or 'r'
        local wrist=track.world(j==0 and l or r,h,eye,delta)
        local axes=tracker:axes(side,delta,pitch,roll)
        xyz(wrist);xyz(axes);xyz(axes.up)
        local target=vec(wrist.x-eye.x,wrist.y-eye.y,wrist.z-eye.z+165)
        local offset=(i+29*j)%88<41 and vec(2,-3,1) or nil
        local a=assert(arms.solve(pose,rigs[j],target,side,previous[j],axes,axes.up,true,65,1/90,offset))
        transform(a.upper);transform(a.lower);transform(a.hand);transform(arms.cuff(rigs[j],a))
        put(a.shoulder_cm,a.link_ratio,a.twist or 0,a.brace)
        xyz(a.ik.bend);put(a.ik.error)
        previous[j]=a
    end
    return table.unpack(output)
end
"""


def samples(count=2048):
    rng = random.Random(42027)

    def orientation():
        q = [rng.gauss(0, 1) for _ in range(4)]
        return [v / math.hypot(*q) for v in q]

    for i in range(count):
        x, y, z = (rng.uniform(-1, 1) for _ in range(3))
        head = orientation()
        if i % 16 == 0:
            angle = math.radians(i % 30 - 105) / 2
            head = (math.sin(angle), 0, 0, math.cos(angle))
        row = [x, y, z, *head]
        for side in (-1, 1):
            row.extend([x + side * rng.uniform(-.3, .7), y + rng.uniform(-.8, .2),
                        z + rng.uniform(-.95, .15), *orientation()])
        row.extend([rng.uniform(-1.e4, 1.e4) for _ in range(3)])
        row.extend([rng.uniform(-179, 179), rng.uniform(-70, 70), rng.uniform(-55, 55)])
        yield row


def xyz(v):
    return [v[k] for k in "xyz"]


def read_recording(path):
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    assert data["runtime"] == "OpenXR" and data["world_to_meters"] == 100
    row = []
    for name in ("local_hmd", "local_left", "local_right"):
        x, y, z = xyz(data[name])
        row.extend([y / 100, z / 100, -x / 100, 0, 0, 0, 1])
    # This file records positions only. Recover the game heading offset
    # from the left-hand direction, then predict the right hand independently.
    h, l = xyz(data["local_hmd"]), xyz(data["local_left"])
    e, w = xyz(data["eye"]), xyz(data["world_left"])
    angle = math.atan2(w[1]-e[1], w[0]-e[0]) - math.atan2(l[1]-h[1], l[0]-h[0])
    row.extend([*e, math.remainder(math.degrees(angle), 360), -40, 0])
    return row, data


def run(exe, mode, rows):
    payload = "".join(" ".join(map(str, row)) + "\n" for row in rows)
    result = subprocess.run([str(exe.resolve()), mode], check=True,
                            text=True, input=payload, stdout=subprocess.PIPE)
    lines = result.stdout.splitlines()
    assert len(lines) == len(rows)
    return [list(map(float, line.split())) for line in lines]


def check_wrists(exe, path):
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    first, *frames = data["samples"]
    lengths = {}
    for hand in ("left", "right"):
        initial = first[hand]
        if initial["shoulder_cm"] != 0 or initial["link_ratio"] != 1 or initial["support"]:
            raise ValueError("This wrist comparison needs an unextended first sample")
        # Only the first frame supplies upper-arm lengths. Its elbows are
        # excluded from the error calculation, as are all supported grips.
        lengths[hand] = math.dist(xyz(initial["rest_shoulder_component"]),
                                  xyz(initial["elbow_component"]))
    rows, reference = [], []
    for frame in frames:
        l, r = (xyz(frame[s]["rest_shoulder_component"]) for s in ("left", "right"))
        right = [b-a for a, b in zip(l, r)]
        for side in ("left", "right"):
            s = frame[side]
            if s["support"]:
                continue
            rows.append([*xyz(s["rest_shoulder_component"]), *right, *xyz(s["target_component"]),
                         lengths[side], s["rest_length_cm"], int(side == "left")])
            reference.append(s)
    if not rows:
        raise ValueError("Missing unbraced wrist poses after calibration")
    wrist_error, elbow_error = 0, 0
    for v, s in zip(run(exe, "--wrists", rows), reference):
        assert len(v) == 8 and all(map(math.isfinite, v))
        wrist_error = max(wrist_error, math.dist(v[:3], xyz(s["actual_component"])))
        elbow_error = max(elbow_error, math.dist(v[3:6], xyz(s["elbow_component"])))
        assert abs(v[6]-s["shoulder_cm"]) <= .01 and abs(v[7]-s["link_ratio"]) <= .001
    # The log lacks body lean and intervening bend history. Test the
    # stationary, unbraced recording to a millimetre rather than bitwise.
    assert wrist_error <= .1 and elbow_error <= .1
    print(f"PASS {data['version']} held-out joints: {len(rows)} unbraced arms, "
          f"max wrist {wrist_error:.3g} cm, max elbow {elbow_error:.3g} cm")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--recording", type=Path)
    parser.add_argument("--wrists", type=Path, help="Optional stationary, unbraced rcvr_wrists.json")
    args = parser.parse_args()
    rows = list(samples())
    if args.recording:
        row, data = read_recording(args.recording)
        rows.append(row)
    oracle = LuaRuntime(unpack_returned_tuples=True).execute(ORACLE)
    worst = 0
    for i, (row, native) in enumerate(zip(rows, run(args.executable, "--replay", rows))):
        expected = oracle(i, *row)
        assert len(native) == len(expected) == 98
        for j, (a, b) in enumerate(zip(native, expected)):
            # atan2(+0,-x) and atan2(-0,-x) differ by one full turn.
            err = abs(math.remainder(a-b, 360) if j in (4, 7) else a-b)
            if not err <= 1.e-6:
                raise ValueError(f"{i=} field={j} native={a}, Lua={b}, {err=}")
            worst = max(worst, err)
    print(f"PASS C++ vs Lua: {len(rows)} frames x 98 fields, max abs error {worst:.3g}")
    if args.recording:
        error = math.dist(native[53:56], xyz(data["world_right"]))
        assert error <= 1.e-6
        print(f"PASS {data['version']} recorded positions: right hand error {error:.3g} cm "
              "(heading reconstructed from left hand, no recorded rotations)")
    if args.wrists:
        check_wrists(args.executable, args.wrists)


if __name__ == "__main__":
    main()
