"""Independent offline check against UE velocity BA device-depth deltas.

Treat V.z = Z(current)-Z(previous) as a *hypothesis*. Compare it with the
previous D32 image at positions predicted from RG. This does not certify FG.
"""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

if __package__:
    from . import raw_motion as raw
    from . import raw_pair as pair
else:
    import raw_motion as raw
    import raw_pair as pair


def delta(ba):
    # The low two bits can be reserved by UE for material flags. Ignore
    # both, conservatively sacrificing at most 3 units in the last place.
    word = (ba[:, 0].astype("<u4") << 16) | (ba[:, 1].astype("<u4") & 0xFFFC)
    return word.view("<f4").astype(float)


def sites(mv, z):
    r,g=mv[...,0],mv[...,1]
    mask=((r>0)&(g>0)&(r<65535)&(g<65535)&(z>0)&
          ((r!=raw.NEUTRAL)|(g!=raw.NEUTRAL)))
    mask[:,[0,-1]]=False
    mask[[0,-1],:]=False
    y,x=raw.sample(mask)
    codes=mv[y,x]
    vz=delta(codes[:,2:])
    fg=z[y,x].astype(float)
    expected=fg-vz
    # Restrict to smooth tilted patches. A silhouette or a flat surface
    # cannot give this independent, subpixel constraint on image motion.
    left,right=z[y,x-1],z[y,x+1]
    top,bottom=z[y-1,x],z[y+1,x]
    grad=.5*np.hypot(right-left,bottom-top)
    curve=np.abs(right+left-2*fg)+np.abs(top+bottom-2*fg)
    plausible=np.isfinite(vz)&(expected>0)&(expected<=1)
    nonzero=plausible&(np.abs(vz)>1e-8*fg)
    keep=nonzero&(grad>fg*1e-5)&(grad<fg*.02)&(curve<.04*grad)
    data={
        "writtenSamples":len(y), "plausibleBA":int(plausible.sum()),
        "nonzeroBA":int(nonzero.sum()),"tiltedSamples":int(keep.sum()),
    }
    # Stable partition by spatial tiles. The fitted offset never observes
    # the evaluation pixels. Both sets and gradient weights are identical
    # for every sign, scale, encoding and static baseline.
    tiles=(x[keep]//32)+(z.shape[1]//32+1)*(y[keep]//32)
    train=((x[keep]//32+y[keep]//32)%2)==0
    data.update(trainTiles=len(np.unique(tiles[train])), testTiles=len(np.unique(tiles[~train])))
    return data,x[keep],y[keep],codes[keep,:2],expected[keep],grad[keep],train


def residual(z, x, y, expected, gradient):
    h,w=z.shape
    valid=(x>=0)&(x<w-1)&(y>=0)&(y<h-1)
    ix,iy=np.floor(x).astype(np.int32).clip(0,w-2),np.floor(y).astype(np.int32).clip(0,h-2)
    a,b,c,d=z[iy,ix],z[iy,ix+1],z[iy+1,ix],z[iy+1,ix+1]
    dx,dy=(x-ix).clip(0,1),(y-iy).clip(0,1)
    projected=(a*(1-dx)+b*dx)*(1-dy)+(c*(1-dx)+d*dx)*dy
    slope_x=(b-a)*(1-dy)+(d-c)*dy
    slope_y=(c-a)*(1-dx)+(d-b)*dx
    err=(projected-expected)/gradient
    return np.where(valid,err,np.inf), slope_x/gradient, slope_y/gradient


def fit_offset(z, x, y, target, grad):
    # Fit one bounded common XY shift, never independent shifts per point.
    # This nuisance fit is not a measurement of either frame's TAA jitter.
    shift=np.zeros(2)
    for _ in range(5):
        e,gx,gy=residual(z,x+shift[0],y+shift[1],target,grad)
        use=(np.abs(e)<4)&(np.hypot(gx,gy)<3)
        if use.sum()<128:
            break
        jac=np.stack((gx[use],gy[use]),axis=1)
        weight=1/(1+(e[use]/.4)**2)
        matrix=(jac.T*weight)@jac
        rhs=(jac.T*weight)@e[use]
        update=np.linalg.solve(matrix+np.eye(2)*1e-4,rhs)
        shift=(shift-update).clip(-1.,1.)
        if np.max(np.abs(update))<1e-5:
            break
    return shift


def evaluate(z0,x,y,target,grad,train,v):
    px,py=x+v[:,0],y+v[:,1]
    shift=fit_offset(z0,px[train],py[train],target[train],grad[train])
    test=~train
    def loss(offset):
        err=np.abs(residual(z0,px[test]+offset[0],py[test]+offset[1],target[test],grad[test])[0])
        return {
            "meanClipped2px":float(np.minimum(err,2.).mean()),
            "medianPx":float(np.median(err)) if np.isfinite(err).sum()>len(err)/2 else None,
            "fractionUnderQuarterPx":float((err<.25).mean()),
            "outOfEye":int((~np.isfinite(err)).sum()),
        }
    return {"fitOffset":shift.tolist(), "heldOut":loss(shift),"unaligned":loss((0,0))}


def report_eye(mv1,z0,z1):
    out={"candidate":None,"diagnostic":"insufficient_tilted_geometry"}
    if any(not np.isfinite(d).all() or d.min()<0 or d.max()>1 for d in (z0,z1)):
        return {**out,"diagnostic":"invalid_depth"}
    if np.array_equal(z0,z1):
        return {**out,"diagnostic":"unchanged_depth"}
    counts,x,y,codes,target,grad,train=sites(mv1,z1)
    out.update(counts)
    if counts["plausibleBA"]<.98*counts["writtenSamples"]:
        return {**out,"diagnostic":"inconsistent_packed_depth"}
    if min(counts["trainTiles"],counts["testTiles"])<3 or min(train.sum(),(~train).sum())<256:
        return out
    # Limit work after filtering. Retain the train/test tile separation.
    if len(x)>40000:
        idx=((np.arange(40000)+.5)*len(x)/40000).astype(int)
        x,y,codes,target,grad,train=(a[idx] for a in (x,y,codes,target,grad,train))
    if min(train.sum(),(~train).sum())<256:
        return out
    out.update(train=int(train.sum()),test=int((~train).sum()))
    scores={"static":evaluate(z0,x,y,target,grad,train,np.zeros((len(x),2)))}
    for codec in raw.CODECS:
        v=raw.decode(codes,z0.shape[1],z0.shape[0],codec)
        for k in pair.SCALES:
            scores[f"{codec}:{k:+g}"]=evaluate(z0,x,y,target,grad,train,v*k)
    def score(key):
        return scores[key]["heldOut"]["meanClipped2px"]
    best,second=sorted(scores,key=score)[:2]
    out.update(scores=scores,best=best,runnerUp=second)
    if best=="static" or score(best)>.35 or scores[best]["heldOut"]["fractionUnderQuarterPx"]<.55:
        out["diagnostic"]="weak_depth_fit"
    elif score(second)-score(best)<max(.08,score(best)*.25):
        out["diagnostic"]="ambiguous_depth_fit"
    else:
        out.update(candidate=best,diagnostic="packed_depth_evidence_only")
    return out


def cross_check(mv0,mv1,z0,z1,fits):
    """Re-use the offset from smooth interiors on *separate* silhouettes.

    The offset is not re-optimised on those edges. Both the depth-step and
    RG write contours are on held-out tiles, matching the training split.
    """
    sites=pair.edge_sites(mv1,z1)
    if sites is None:
        return None
    h,w=z1.shape
    x,y,dx,dy,de,me=sites
    test=(x//32+y//32)%2!=0
    cells=(y//pair.TILE)*((w+pair.TILE-1)//pair.TILE)+x//pair.TILE
    prev=mv0[...,0]>0
    scores={}
    for key,fit in fits.items():
        if key=="static":
            v=np.zeros((len(x),2))
        else:
            codec,k=key.split(":")
            v=raw.decode(mv1[y,x,:2],w,h,codec)*float(k)
        ds,ms,_=pair.support_scores(z0,prev,x,y,dx,dy,z1[y,x],v+fit["fitOffset"])
        scores[key]={"depth":pair.aggregate(ds,test & (de!=0),cells),
                     "writeMask":pair.aggregate(ms,test & (me!=0),cells)}
    return {"scores":scores, "depth":pair.evidence(scores,"depth"),
            "writeMask":pair.evidence(scores,"writeMask")}


def analyze(directory,game,*,rects=None,trace=None,depth_plane="z",motion_plane="mv"):
    timing=pair.timeline(trace,depth_plane,motion_plane)
    planes,size,_=pair.read(directory,game,depth_plane,motion_plane)
    crops=raw.geometry(game,size,rects)
    report={
        "game":game, "verified":False,"selectedCodec":None, "stereoDepthCandidate":None,
        "timeline":timing, "eyes":[], "size":list(size), "rects":[list(r) for r in crops],
        "assumption":"BA packs current device Z minus earlier Z; low two bits ignored",
        "metric":"Absolute depth residual divided by local depth gradient, measured on held-out tiles",
        "limitation":"Uses written motion interiors only. No verification of background, jitter, colour or XR.",
    }
    if timing["adjacent"] is False:
        return {**report,"diagnostic":"non_adjacent_or_misaligned_sources"}
    slices=[np.s_[y:y+h,x:x+w] for x,y,w,h in crops]
    for region in slices:
        eye=report_eye(*(planes[k][region] for k in ("mv1","z0","z1")))
        if "scores" in eye:
            edges=cross_check(*(planes[k][region] for k in ("mv0","mv1","z0","z1")),eye["scores"])
            eye["heldOutEdges"]=edges
            if edges and any(edges[k]["candidate"] not in (None,eye["candidate"]) for k in ("depth","writeMask")):
                eye.update(candidate=None,diagnostic="inconsistent_edge_evidence")
        report["eyes"].append(eye)
    a,b=(eye["candidate"] for eye in report["eyes"])
    if not a or not b:
        report["diagnostic"]="inconclusive"
    elif a!=b:
        report["diagnostic"]="eyes_disagree"
    elif all(np.array_equal(p[slices[0]],p[slices[1]]) for p in planes.values()):
        report["diagnostic"]="duplicate_eye_data"
    else:
        report.update(stereoDepthCandidate=a, diagnostic="packed_depth_evidence_only" if timing["adjacent"]
                      else "packed_depth_evidence_timing_unconfirmed")
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    parser.add_argument("--directory",type=Path,default=Path(".qa/native38/readout"))
    parser.add_argument("--trace",type=Path)
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--depth-plane",choices=("z","zlate","zlast"),default="z")
    parser.add_argument("--rects",type=int,nargs=8)
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if args.report:
        files={args.directory/f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate") for i in (0,1) for ext in ("json","raw")}
        if args.trace:
            files.add(args.trace)
        if args.report.resolve() in {p.resolve() for p in files}:
            parser.error("output would overwrite input")
    try:
        data=analyze(args.directory,args.game,trace=args.trace,rects=args.rects,depth_plane=args.depth_plane,motion_plane=args.motion_plane)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,data["diagnostic"],data["stereoDepthCandidate"])
            for i,eye in enumerate(data["eyes"]):
                print("LR"[i],eye["diagnostic"],eye.get("test"))
                for key in ["static",eye.get("best"),eye.get("runnerUp")]:
                    if key and "scores" in eye:
                        print(key,eye["scores"][key])
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0 if data["stereoDepthCandidate"] else 3


if __name__=="__main__":
    sys.exit(main())
