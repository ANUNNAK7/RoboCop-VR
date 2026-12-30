"""Stereo depth consistency for parallel views with a shared optical centre.

Only determines the ratio fx * baseline / near, not the individual factors.
No GPU access and no runtime settings are changed.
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


def sample(z, mask):
    """Fixed tilted-surface samples for all coefficients. No opposite-eye data."""
    y,x=raw.sample((z>0)&mask)
    interior=(x>0)&(x<z.shape[1]-1)
    y,x=y[interior],x[interior]
    a=z[y,x].astype(float)
    b,c=z[y,x-1],z[y,x+1]
    slope=.5*np.abs(b-c)
    keep=(slope>a*1.e-5)&(slope<a*.02)&(np.abs(b+c-2*a)<.04*slope)
    x,y,a,slope=(v[keep] for v in (x,y,a,slope))
    if len(x)>24000:
        idx=((np.arange(24000)+.5)*len(x)/24000).astype(int)
        x,y,a,slope=(v[idx] for v in (x,y,a,slope))
    train=(x//32+y//32)%2==0
    tiles=(x//32)+(z.shape[1]//32+1)*(y//32)
    return x,y,a,slope,train,tiles


def errors(z, x, y, a, slope, k):
    """Interpolated inverse depth, normalised by source horizontal gradient."""
    u=x+k*a
    valid=(u>=0)&(u<z.shape[1]-1)
    i=np.floor(u).astype(np.int32).clip(0,z.shape[1]-2)
    q=z[y,i]*(1-(u-i))+z[y,i+1]*(u-i)
    return np.where(valid & (q>0),np.abs(q-a)/slope,np.inf)


def measure(z, other, mask, direction, fx, baseline):
    result={"diagnostic":"insufficient_support","nearCmIfAssumed":None}
    if z.shape!=other.shape or z.shape!=mask.shape or direction not in (-1,1):
        raise ValueError("unmatched stereo planes or direction")
    if min(z.shape)<3 or not (np.isfinite(fx) and np.isfinite(baseline) and fx>0 and baseline>0):
        raise ValueError("invalid projection or dimensions")
    if any((not np.isfinite(a).all() or a.min()<0 or a.max()>1) for a in (z,other)):
        return {**result,"diagnostic":"invalid_depth"}
    if np.array_equal(z,other):
        return {**result,"diagnostic":"duplicate_depth"}
    x,y,a,g,train,tiles=sample(z,mask)
    result.update(train=int(train.sum()),test=int((~train).sum()),
                  trainTiles=len(np.unique(tiles[train])),testTiles=len(np.unique(tiles[~train])))
    if min(result["train"],result["test"])<256 or min(result["trainTiles"],result["testTiles"])<3:
        return result
    # Search a broad log range, fixed independently of the data. A robust
    # median rejects occluded samples. A sparse training set keeps it cheap.
    ids=np.flatnonzero(train)
    ids=ids[::max(1,(len(ids)+1535)//1536)]
    fitting=[v[ids] for v in (x,y,a,g)]
    def objective(k):
        err=errors(other,*fitting,direction*k)
        return float(np.median(np.minimum(err,1.e6)))
    lo,hi=np.log(.02*z.shape[1]),np.log(25*z.shape[1])
    for n in (257,41,41,41):
        values=np.linspace(lo,hi,n)
        best=int(np.argmin([objective(k) for k in np.exp(values)]))
        if best in (0,n-1):
            return {**result,"diagnostic":"fit_out_of_range"}
        lo,hi=values[best-1],values[best+1]
    scale=float(np.exp(.5*(lo+hi)))
    test=[v[~train] for v in (x,y,a,g)]
    def validation(k):
        err=errors(other,*test,direction*k)
        return {"medianPx":float(np.median(np.minimum(err,1.e6))),
                "fractionUnderQuarterPx":float((err<.25).mean()),
                "outsideOrEmpty":int((~np.isfinite(err)).sum())}
    fit,zero,reversed_sign=validation(scale),validation(0.),validation(-scale)
    result.update(fit=fit,zero=zero,oppositeSign=reversed_sign,
                  disparityPerDeviceZ=scale,
                  medianDisparityPx=float(np.median(test[2])*scale))
    if (fit["medianPx"]>.15 or fit["fractionUnderQuarterPx"]<.60
            or min(zero["medianPx"],reversed_sign["medianPx"])<max(.5,fit["medianPx"]*4)
            or result["medianDisparityPx"]<.5):
        return {**result,"diagnostic":"inconclusive"}
    result.update(nearCmIfAssumed=fx*baseline/scale,diagnostic="stereo_depth_evidence_only")
    return result


def analyze(directory, game, *, depth_plane, baseline_cm, fov_x, trace=None, rects=None,motion_plane="mv"):
    if not (.01<=baseline_cm<=100 and 5<=fov_x<=170):
        raise ValueError("invalid assumed projection")
    planes,size,_=pair.read(directory,game,depth_plane,motion_plane)
    crops=raw.geometry(game,size,rects)
    slices=[np.s_[y:y+h,x:x+w] for x,y,w,h in crops]
    fx=crops[0][2]*.5/np.tan(np.deg2rad(fov_x*.5))
    timing=pair.timeline(trace,depth_plane,motion_plane)
    out={"game":game,"depthPlane":depth_plane,"size":size,"rects":crops,"timeline":timing,
         "verified":False,"nearCmIfAssumed":None,"frames":[],"diagnostic":"inconclusive",
         "assumptions":{"baselineCm":baseline_cm,"fovXDegrees":fov_x,"fxPixels":fx,
                        "model":"parallel, common principal point, infinite reversed Z"},
         "limitation":"Only fx * baseline / near is observable. No runtime calibration or FG validation."}
    if timing["adjacent"] is False:
        out["diagnostic"]="non_adjacent_or_misaligned_sources"
        return out
    estimates=[]
    for frame in ("0","1"):
        eyes=[]
        for eye,region in enumerate(slices):
            z,other=(planes["z"+frame][s] for s in (region,slices[1-eye]))
            v=planes["mv"+frame][region]
            written=(v[...,0]>0)&(v[...,1]>0)
            absent=(v[...,0]==0)&(v[...,1]==0)
            values={}
            for key,mask in (("written",written),("zeroRG",absent)):
                values[key]=measure(z,other,mask,1 if eye else -1,fx,baseline_cm)
            eyes.append(values)
        out["frames"].append(eyes)
    # At least one surface class must explain both directions and both frames.
    # A conflict with another reliable class invalidates the combined result.
    complete=False
    for key in ("written","zeroRG"):
        rows=[eye[key]["nearCmIfAssumed"] for eyes in out["frames"] for eye in eyes]
        complete |= all(value is not None for value in rows)
        estimates.extend(value for value in rows if value is not None)
    if complete:
        if max(estimates)/min(estimates)>1.005:
            out["diagnostic"]="inconsistent_depth_scales"
        else:
            out.update(nearCmIfAssumed=float(np.median(estimates)),
                       diagnostic="stereo_depth_evidence_only" if timing["adjacent"]
                       else "stereo_depth_evidence_timing_unconfirmed")
    return out


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    parser.add_argument("--directory",type=Path,required=True)
    parser.add_argument("--trace",type=Path)
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--depth-plane",choices=("z","zlate","zlast"),required=True)
    parser.add_argument("--rects",type=int,nargs=8)
    parser.add_argument("--report",type=Path)
    parser.add_argument("--baseline-cm",type=float,required=True)
    parser.add_argument("--fov-x",type=float,required=True)
    args=parser.parse_args()
    if args.report:
        files={args.directory/f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate")
               for i in (0,1) for ext in ("json","raw")}
        if args.trace:
            files.add(args.trace)
        if args.report.resolve() in {p.resolve() for p in files}:
            parser.error("output would overwrite input")
    try:
        data=analyze(args.directory,args.game,trace=args.trace,depth_plane=args.depth_plane,motion_plane=args.motion_plane,rects=args.rects,
                     baseline_cm=args.baseline_cm,fov_x=args.fov_x)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,data["diagnostic"],data["nearCmIfAssumed"])
            for i,eyes in enumerate(data["frames"]):
                for eye,classes in zip("LR",eyes):
                    for key,v in classes.items():
                        print(i,eye,key,v["diagnostic"],v["nearCmIfAssumed"],v.get("fit"))
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0 if data["nearCmIfAssumed"] else 3


if __name__=="__main__":
    sys.exit(main())
