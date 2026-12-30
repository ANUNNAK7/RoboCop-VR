"""Compare the same tracking and two-arm workload, outside the game.

Both loops consume 512 precomputed OpenXR poses. No calls across the Python
boundary per sample and no file I/O or result formatting in the timed loop.
"""
import argparse
import math
from pathlib import Path
import re
import statistics
import subprocess
import time

from compare_lua import LuaRuntime, ORACLE

# Share the mock pose reader and immutable rigs with the parity test.
SETUP = ORACLE.split("local body=0")[0]
RUN = """
local eye,offset=vec(0,0,165),vec(2,-3,1)
local function solve(hand,head,side,j,prev,brace)
    local wrist=track.world(hand,head,eye,inputs[22])
    local axis=tracker:axes(side,inputs[22],-40,0)
    local a=arms.solve(pose,rigs[j],wrist,side,prev,axis,axis.up,true,65,1/90,brace)
    return a,arms.cuff(rigs[j],a)
end
return function(rows,n)
    local a,b,ac,bc
    local checksum=0
    for i=0,n-1 do
        inputs=rows[i%512+1]
        local h,l,r,yaw=tracker:read()
        tracker:view(inputs[22])
        a,ac=solve(l,h,'l',0,a,i%130<95 and offset or nil)
        b,bc=solve(r,h,'r',1,b,nil)
        checksum=checksum+yaw+inputs[22]+a.lower.p.z+bc.p.x+a.hand.q.w+b.lower.q.z
    end
    return checksum
end
"""


def rotation(axis, angle):
    q = [0.0, 0.0, 0.0, math.cos(math.radians(angle) / 2)]
    q[axis] = math.sin(math.radians(angle) / 2)
    return q


def product(a, b):
    x, y, z, w = a
    u, v, t, s = b
    return [w*u+x*s+y*t-z*v, w*v-x*t+y*s+z*u, w*t+x*v-y*u+z*s, w*s-x*u-y*v-z*t]


def samples():
    for i in range(512):
        s, c = math.sin(i*math.tau/512), math.cos(i*math.tau/512)
        yield [
            0, 1.65, .03*c, *product(rotation(1,21*s), rotation(0,8*c)),
            -.26+.1*s, 1.44+.2*c, -.54+.1*c, *product(rotation(0,32+c*17), rotation(2,-80*s)),
            .24+.12*s, 1.46+.2*c, -.44-.17*s, *product(rotation(0,43+s*17), rotation(2,24*c)), 4*s,
        ]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    cpp = subprocess.check_output([args.executable.resolve(), "--bench"], text=True).strip()
    print(cpp, flush=True)
    stats = re.search(r"5 x (\d+) synthesized frames: median ([0-9.]+) us, .*checksum ([0-9.]+)", cpp)
    if not stats:
        raise RuntimeError("native benchmark output changed")
    n, native, expected = int(stats[1]), float(stats[2]), float(stats[3])
    lua = LuaRuntime(unpack_returned_tuples=True)
    rows = lua.table_from([lua.table_from(row) for row in samples()])
    run = lua.execute(SETUP + RUN)
    elapsed = []
    checksum = 0.0
    for i in range(6):
        start = time.perf_counter()
        result = run(rows, n)
        us = (time.perf_counter() - start) * 1e6 / n
        checksum += result
        if not math.isclose(result, expected/6, rel_tol=1e-9, abs_tol=.001):
            raise ValueError(f"Different workloads {result} and {expected/6}")
        if i:
            elapsed.append(us)
    median = statistics.median(elapsed)
    print(f"Lua 5.4 5 x {n}: median {median:.3f} us, range {min(elapsed):.3f}..{max(elapsed):.3f} us, checksum {checksum:.4f}")
    print(f"PASS matched solvers only: {median-native:.3f} us/frame difference. No game, XR calls or rendering.")


if __name__ == "__main__":
    main()
