"""Compare adjacent raw UE frames using foreground depth edges, without GPU access.

Requires four paired readouts and their sidecars. Edge agreement is corroborating
evidence only. No output of this program authorises a production motion codec.
"""
import argparse
import json
from pathlib import Path
import re
import sys

import numpy as np

if __package__:
    from . import raw_motion as raw
else:
    import raw_motion as raw


SCALES = (1., -1., .5, -.5, 2., -2.)
DIRECTIONS = ((1,0),(-1,0),(0,1),(0,-1))
DEPTH_JUMP = 0.08
PER_SIDE = 6144
TILE = 24
MIN_EDGES = 48
MIN_TILES = 3
MIN_MATCHES = 24
SAVE = re.compile(r"RCVR_READ save plane=(mv|mvbase|z|zlate|zlast) sample=(\d+) frame=(\d+) serial=(\d+) to=[0-9a-fA-F]+ hr=([0-9a-fA-F]+)")


def timeline(path,depth_plane="z",motion_plane="mv"):
    if path is None:
        return {"source": None, "adjacent": None}
    rows = {}
    with Path(path).open("r", encoding="utf-8-sig", errors="replace") as log:
        for line in log:
            match = SAVE.search(line)
            if not match:
                continue
            plane, index, frame, serial, hr = match.groups()
            if plane not in (motion_plane,depth_plane):
                continue
            key = ("mv" if plane==motion_plane else "z")+index
            if key in rows or int(hr,16) or not int(serial):
                raise ValueError(f"{path} duplicate or failed readout for {key}")
            rows[key] = {"frame": int(frame), "serial": int(serial)}
    if set(rows) != {"mv0","mv1","z0","z1"}:
        raise ValueError(f"{path} missing successful RCVR_READ save rows")
    tags = {k:v["frame"] for k,v in rows.items()}
    adjacent = (tags["mv0"] == tags["z0"] and tags["mv1"] == tags["z1"] == tags["z0"]+1
                and all(rows[k+"0"]["serial"] == rows[k+"1"]["serial"] for k in ("z","mv"))
                and rows["z0"]["serial"] != rows["mv0"]["serial"])
    return {"source": str(path), "depthPlane":depth_plane,"motionPlane":motion_plane,"adjacent": adjacent, "readouts": rows}


def read(directory, game,depth_plane="z",motion_plane="mv"):
    if depth_plane not in ("z","zlate","zlast"):
        raise ValueError("unknown depth plane name")
    if motion_plane not in ("mv","mvbase"):
        raise ValueError("unknown motion plane name")
    planes, info = {}, {}
    size = None
    for name in ("mv0","mv1","z0","z1"):
        kind = "motion" if name.startswith("mv") else "depth"
        file_name = (motion_plane if kind=="motion" else depth_plane)+name[-1]
        path = Path(directory) / f"{game}-{file_name}.raw"
        meta = raw.sidecar(path,kind)
        if not meta:
            raise ValueError(f"{path} missing readout metadata")
        wh = (meta["width"],meta["height"])
        if size is not None and wh != size:
            raise ValueError("the four sources do not share an atlas")
        size = wh
        if name[-1] == "1":
            old = info[name[:-1]+"0"]["metadata"]
            if any(meta[k] != old[k] for k in ("viewFormat","copyFormat","pixelBytes","resourceFormat")):
                raise ValueError("source format changed between readouts")
        planes[name], info[name] = raw.plane(path,kind,size,None,meta["pixelBytes"],meta)
    return planes, size, info


def edge_sites(rg, z):
    """Fixed sample set for all hypotheses. No selection using the earlier image."""
    h,w = z.shape
    valid = ((z > 0) & (rg[...,0] > 0) & (rg[...,1] > 0)
             & (rg[...,0] < 65535) & (rg[...,1] < 65535))
    active = valid & ((rg[...,0] != raw.NEUTRAL) | (rg[...,1] != raw.NEUTRAL))
    fields = []
    center = np.s_[1:h-1,1:w-1]
    for dx,dy in DIRECTIONS:
        neighbor = np.s_[1+dy:h-1+dy,1+dx:w-1+dx]
        # Reverse Z puts the foreground on the high side. Always take the
        # vector from that side, even at an object/background discontinuity.
        edge = z[neighbor] <= z[center]*(1.-DEPTH_JUMP)
        border = (rg[neighbor][...,0] == 0) & (rg[neighbor][...,1] == 0)
        idx = np.flatnonzero(active[center] & (edge | border))
        if not len(idx):
            continue
        if len(idx) > PER_SIDE:
            idx = idx[((np.arange(PER_SIDE)+.5)*len(idx)/PER_SIDE).astype(np.int64)]
        y,x = np.divmod(idx,w-2)
        fields.append(np.stack((x+1, y+1, np.full_like(x,dx),np.full_like(y,dy),
                                edge[y,x],border[y,x]),axis=1))
    return np.concatenate(fields).T if fields else None


def support_scores(z, written, x, y, dx, dy, zfg, vector):
    """Score nearby earlier edges with matching polarity and surface depth.

    All hypotheses include exactly the same samples. Outside-eye candidates
    score zero and can never read a neighbour's texture.
    """
    h,w = z.shape
    px,py = x + vector[:,0], y + vector[:,1]
    ix,iy = np.rint(px).astype(np.int64),np.rint(py).astype(np.int64)
    depth_score = np.zeros(len(x))
    mask_score = np.zeros(len(x))
    inside = (px >= -.5) & (px < w-.5) & (py >= -.5) & (py < h-.5)
    for ox in (-1,0,1):
        for oy in (-1,0,1):
            u,v = ix+ox,iy+oy
            ok = inside & (u>=1) & (u<w-1) & (v>=1) & (v<h-1)
            if not ok.any():
                continue
            u,v = u[ok],v[ok]
            xn,yn = u+dx[ok],v+dy[ok]
            surface, back = z[v,u], z[yn,xn]
            # One-pixel tolerance for quantisation and temporal subpixel jitter.
            distance = (px[ok]-u)**2+(py[ok]-v)**2
            kernel = np.exp(-.5*distance)
            ratio = np.minimum(surface,zfg[ok])/np.maximum(surface,zfg[ok])
            similarity = np.minimum(1.,1.1*ratio)**2
            oriented = (surface > 0) & (back <= surface*(1.-DEPTH_JUMP))
            depth_score[ok] = np.maximum(depth_score[ok], kernel*similarity*oriented)
            boundary = written[v,u] & ~written[yn,xn]
            mask_score[ok] = np.maximum(mask_score[ok],kernel*boundary)
    return depth_score,mask_score,~inside


def aggregate(values, selection, cells):
    total = int(selection.sum())
    if not total:
        return {"samples":0,"tiles":0,"matches":0,"matchedTiles":0,"score":None}
    labels, freq = np.unique(cells[selection],return_inverse=True,return_counts=True)[1:]
    means = np.bincount(labels,weights=values[selection])/freq
    matched = selection & (values >= .5)
    return {"samples":total, "tiles":len(freq), "matches":int(matched.sum()),
            "matchedTiles":len(np.unique(cells[matched])), "score":float(means.mean())}


def evidence(table, key):
    """Independent ranking for depth silhouettes, normals and motion masks."""
    initial = table["static"][key]
    result = {"candidate":None,"diagnostic":"insufficient_sites"}
    if initial["samples"] < MIN_EDGES or initial["tiles"] < MIN_TILES:
        return result
    ranking = sorted(table,key=lambda k: table[k][key]["score"],reverse=True)
    best = table[ranking[0]][key]
    runner = table[ranking[1]][key]
    improvement = best["score"]-initial["score"]
    margin = best["score"]-runner["score"]
    result.update(best=ranking[0], runnerUp=ranking[1],gainOverStatic=improvement,
                  margin=margin,bestScore=best["score"],staticScore=initial["score"])
    if ranking[0] == "static":
        result["diagnostic"]="static_equal_or_better"
    elif best["matches"] < MIN_MATCHES or best["matchedTiles"] < MIN_TILES or best["score"]<.20:
        result["diagnostic"]="weak_edge_support"
    elif improvement < max(.05, .2*best["score"]):
        result["diagnostic"]="little_gain_over_static"
    elif margin < max(.025,.08*best["score"]):
        result["diagnostic"]="ambiguous_scale_or_sign"
    else:
        result.update(candidate=ranking[0], diagnostic="edge_evidence_only")
    return result


def eye_report(mv0,mv1,z0,z1):
    h,w=z1.shape
    result = {"depthCandidate":None,"diagnostic":"not_evaluated"}
    if min(w,h)<8:
        raise ValueError("too small to match silhouettes")
    if any(not np.isfinite(a).all() or a.min()<0 or a.max()>1 for a in (z0,z1)):
        return {**result,"diagnostic":"invalid_depth"}
    prev = mv0[...,0] > 0
    current = mv1[...,0] > 0
    result.update(writtenPrevious=int(prev.sum()), writtenCurrent=int(current.sum()),
                  changedDepthPixels=int(np.count_nonzero(z0!=z1)),
                  changedWriteMaskPixels=int(np.count_nonzero(prev!=current)))
    if not prev.any() or not current.any():
        return {**result,"diagnostic":"missing_written_velocity"}
    if not np.any(z0) or not np.any(z1):
        return {**result,"diagnostic":"empty_depth"}
    if not result["changedDepthPixels"]:
        return {**result,"diagnostic":"unchanged_depth"}
    sites=edge_sites(mv1,z1)
    if sites is None:
        return {**result,"diagnostic":"no_moving_edges"}
    x,y,dx,dy,is_depth,is_mask=sites
    depth = is_depth.astype(bool)
    mask = is_mask.astype(bool)
    cells = (y//TILE)*((w+TILE-1)//TILE)+x//TILE
    coords = mv1[y,x,:2]
    models={"static":np.zeros((len(x),2))}
    for codec in raw.CODECS:
        vectors=raw.decode(coords,w,h,codec)
        for k in SCALES:
            models[f"{codec}:{k:+g}"]=vectors*k
    scores={}
    for name,v in models.items():
        d,m,off = support_scores(z0,prev,x,y,dx,dy,z1[y,x],v)
        scores[name] = {
            "depth":aggregate(d,depth,cells),
            "normalX":aggregate(d,depth & (dx!=0),cells),
            "normalY":aggregate(d,depth & (dy!=0),cells),
            "writeMask":aggregate(m,mask,cells),
            "offscreen":int(off.sum()),
            "medianSpeedPx":float(np.median(np.hypot(v[:,0],v[:,1]))),
        }
    review={name:evidence(scores,name) for name in ("depth","normalX","normalY","writeMask")}
    candidate=review["depth"]["candidate"]
    diagnostic=review["depth"]["diagnostic"]
    # A moving write mask is useful corroboration, never sufficient on its own.
    if candidate and any(item["candidate"] not in (candidate,None) for item in review.values()):
        candidate=None
        diagnostic="contradictory_axes_or_mask"
    result.update(depthCandidate=candidate, diagnostic=diagnostic, sites=len(x),
                  evidence=review, scores=scores)
    return result


def analyze(directory,game,*,rects=None,trace=None,depth_plane="z",motion_plane="mv"):
    timing=timeline(trace,depth_plane,motion_plane)
    planes,size,info=read(directory,game,depth_plane,motion_plane)
    crops=raw.geometry(game,size,rects)
    result={"game":game, "size":list(size), "rects":[list(r) for r in crops],
            "files":info, "timeline":timing, "verified":False, "selectedCodec":None,
            "stereoEdgeCandidate":None, "eyes":[],
            "scaleConvention":"current->previous pixels, multiplier of each proposed decode",
            "limits":"Not a colour reprojection, camera-motion, jitter or HMD test. Counts do not certify pairing."}
    if timing["adjacent"] is False:
        return {**result, "diagnostic":"non_adjacent_or_misaligned_sources"}
    inputs = [{name:plane[y:y+h,x:x+w] for name,plane in planes.items()} for x,y,w,h in crops]
    same = {key:np.array_equal(inputs[0][key],inputs[1][key]) for key in planes}
    result["identicalEyes"] = same
    for eye in inputs:
        result["eyes"].append(eye_report(**eye))
    left,right=(eye["depthCandidate"] for eye in result["eyes"])
    if not left or not right:
        result["diagnostic"]="inconclusive"
    elif all(same.values()):
        result["diagnostic"]="duplicate_eye_data"
    elif left!=right:
        result["diagnostic"]="eyes_disagree"
    else:
        result["stereoEdgeCandidate"]=left
        result["diagnostic"]="edge_evidence_only" if timing["adjacent"] else "edge_evidence_timing_unconfirmed"
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",required=True,choices=("rc","ub"))
    parser.add_argument("--directory",type=Path,default=Path(".qa/native38/readout"))
    parser.add_argument("--trace",type=Path,help="ReShade log with four RCVR_READ save records")
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--depth-plane",choices=("z","zlate","zlast"),default="z")
    parser.add_argument("--rects", type=int,nargs=8,metavar=("LX","LY","LW","LH","RX","RY","RW","RH"))
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if args.report:
        inputs=[args.directory / f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate") for i in (0,1) for ext in ("json","raw")]
        if args.trace:
            inputs.append(args.trace)
        if args.report.resolve() in {p.resolve() for p in inputs}:
            parser.error("output would overwrite an input")
    try:
        report=analyze(args.directory,args.game,rects=args.rects,trace=args.trace,depth_plane=args.depth_plane,motion_plane=args.motion_plane)
        payload=json.dumps(report,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,report["diagnostic"],report["stereoEdgeCandidate"])
            for i,eye in enumerate(report["eyes"]):
                print("LR"[i],eye["diagnostic"],eye.get("evidence",{}).get("depth",{}))
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0 if report["stereoEdgeCandidate"] else 3


if __name__=="__main__":
    sys.exit(main())
