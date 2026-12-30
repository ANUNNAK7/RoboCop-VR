"""Motion-only coverage and silhouette checks, deliberately independent of depth."""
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


def summary(mv):
    r,g=mv[...,0],mv[...,1]
    h,w=r.shape
    clear=(r==0)&(g==0)
    neutral=(r==raw.NEUTRAL)&(g==raw.NEUTRAL)
    support=(r>0)&(g>0)&(r<65535)&(g<65535)&~neutral
    y,x=raw.sample(support)
    codes=mv[y,x,:2]
    written=r>0
    return {
        "pixels":w*h,"written":int(written.sum()),"fraction":float(written.mean()),
        "clearRG":int(clear.sum()),"neutral":int(neutral.sum()),
        "oneZeroComponent":int(((r==0)^(g==0)).sum()),
        "activeColumns":int(written.any(axis=0).sum()), "activeRows":int(written.any(axis=1).sum()),
        "hypotheses":{c:raw.motion_stats(raw.decode(codes,w,h,c),x,y,w,h) for c in raw.CODECS}
    }


def sites(rg):
    h,w=rg.shape[:2]
    live=(rg[...,0]>0)&(rg[...,1]>0)&(rg[...,0]<65535)&(rg[...,1]<65535)
    live&=(rg[...,0]!=raw.NEUTRAL)|(rg[...,1]!=raw.NEUTRAL)
    missing=(rg[...,0]==0)&(rg[...,1]==0)
    entries=[]
    for dx,dy in pair.DIRECTIONS:
        mask=live[1:-1,1:-1]&missing[1+dy:h-1+dy,1+dx:w-1+dx]
        idx=np.flatnonzero(mask)
        if not len(idx):
            continue
        if len(idx)>pair.PER_SIDE:
            idx=idx[((np.arange(pair.PER_SIDE)+.5)*len(idx)/pair.PER_SIDE).astype(np.int64)]
        y,x=np.divmod(idx,w-2)
        entries.append(np.stack((x+1,y+1,np.full_like(x,dx),np.full_like(y,dy)),axis=1))
    return np.concatenate(entries).T if entries else None


def contrast(prev,x,y,dx,dy):
    """Signed mask change across the displaced contour. Off-image counts as zero."""
    h,w=prev.shape
    inside=((x>=0)&(x<w-1)&(y>=0)&(y<h-1)&
            (x+dx>=0)&(x+dx<w-1)&(y+dy>=0)&(y+dy<h-1))
    # Index clipping for array bounds must not affect valid positions at
    # either border. Clamp each of the two lookups independently.
    ix,iy=np.floor(x).astype(np.int32).clip(0,w-2),np.floor(y).astype(np.int32).clip(0,h-2)
    tx,ty=x-ix,y-iy
    def at(a,b):
        return ((1.-tx)*prev[b,a]+tx*prev[b,a+1])*(1.-ty) + ((1.-tx)*prev[b+1,a]+tx*prev[b+1,a+1])*ty
    return np.where(inside,at(ix,iy)-at((ix+dx).clip(0,w-2),(iy+dy).clip(0,h-2)),0.)


def score(prev,x,y,dx,dy,train,v):
    # Every candidate gets the same bounded nuisance parameter. Fit only
    # on alternating tiles to avoid ranking on the optimisation samples.
    px,py=x+v[:,0],y+v[:,1]
    def objective(shift,subset):
        return float(contrast(prev,px[subset]+shift[0],py[subset]+shift[1],dx[subset],dy[subset]).mean())
    offsets=[(a,b) for a in (0,-.5,.5,-1,1) for b in (0,-.5,.5,-1,1)]
    shift=max(offsets,key=lambda s:objective(s,train))
    for step in (.25,.125):
        offsets=[(shift[0]+a,shift[1]+b) for a in (0,-step,step) for b in (0,-step,step)
                 if abs(shift[0]+a)<=1 and abs(shift[1]+b)<=1]
        shift=max(offsets,key=lambda s:objective(s,train))
    return {"fitOffset":shift,"heldOut":objective(shift,~train),"unaligned":objective((0,0),~train)}


def report_eye(mv0,mv1):
    out={"candidate":None,"diagnostic":"insufficient_moving_boundaries",
         "frame0":summary(mv0),"frame1":summary(mv1)}
    edges=sites(mv1)
    if edges is None:
        return out
    x,y,dx,dy=edges
    h,w=mv1.shape[:2]
    prev=mv0[...,0]>0
    train=(x//24+y//24)%2==0
    out.update(train=int(train.sum()),test=int((~train).sum()))
    if min(train.sum(),(~train).sum())<64 or not prev.any():
        return out
    scores={"static":score(prev,x,y,dx,dy,train,np.zeros((len(x),2)))}
    for c in raw.CODECS:
        v=raw.decode(mv1[y,x,:2],w,h,c)
        for k in pair.SCALES:
            scores[f"{c}:{k:+g}"]=score(prev,x,y,dx,dy,train,v*k)
    def value(key):
        return scores[key]["heldOut"]
    best,second=sorted(scores,key=value,reverse=True)[:2]
    out.update(scores=scores,best=best,runnerUp=second)
    if best=="static" or value(best)<.25 or value(best)-value("static")<.10:
        out["diagnostic"]="weak_motion_mask"
    elif value(best)-value(second)<.08:
        out["diagnostic"]="ambiguous_motion_mask"
    else:
        out.update(candidate=best,diagnostic="mask_evidence_only")
    return out


def analyze(directory,game,*,rects=None,preview=None,motion_plane="mv"):
    planes=[]
    size=None
    if motion_plane not in ("mv","mvbase"):
        raise ValueError("unknown motion plane name")
    for index in (0,1):
        path=Path(directory)/f"{game}-{motion_plane}{index}.raw"
        meta=raw.sidecar(path,"motion")
        if not meta:
            raise ValueError(f"{path} missing sidecar")
        wh=meta["width"],meta["height"]
        if size and size!=wh:
            raise ValueError("two motion atlases must have identical size")
        size=wh
        planes.append(raw.plane(path,"motion",size,None,8,meta)[0])
    crops=raw.geometry(game,size,rects)
    report={
        "game":game,"motionPlane":motion_plane,"eyes":[],"size":size,"rects":crops,"verified":False,"selectedCodec":None,
        "warning":"Velocity write mask only. No depth, geometry, jitter or background reconstruction is certified.",
        "metric":"Signed bilinear mask contrast on displaced contours in held-out tiles, higher is better.",
    }
    for x,y,w,h in crops:
        report["eyes"].append(report_eye(*(p[y:y+h,x:x+w] for p in planes)))
    if preview:
        from PIL import Image,ImageDraw
        tw,th=440,round(440*crops[0][3]/crops[0][2])
        canvas=Image.new("RGB",(tw*2+30,th+58),"#121720")
        draw=ImageDraw.Draw(canvas)
        draw.text((10,8),f"{game.upper()}   RG write mask    |    cyan = both    orange = frame 0 only    pink = frame 1 only    black = no writes")
        for i,(x,y,w,h) in enumerate(crops):
            a,b=(p[y:y+h,x:x+w,0]>0 for p in planes)
            rgb=np.zeros((h,w,3),"u1")
            rgb[a&b]=[80,200,215]
            rgb[a&~b]=[245,158,66]
            rgb[b&~a]=[243,60,150]
            off=10+(tw+10)*i
            canvas.paste(Image.fromarray(rgb).resize((tw,th),Image.Resampling.BOX),(off,29))
            draw.text((off,th+34),f"{'LR'[i]}   {a.mean():.2%}  ->  {b.mean():.2%}")
        canvas.save(preview,format="PNG")
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    parser.add_argument("--directory",type=Path,default=Path(".qa/native38/readout"))
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--rects",type=int,nargs=8)
    parser.add_argument("--preview",type=Path)
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    outputs=[p.resolve() for p in (args.report,args.preview) if p]
    inputs={(args.directory/f"{args.game}-{k}{i}.{ext}").resolve()
            for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate") for i in (0,1) for ext in ("json","raw")}
    if len(set(outputs))!=len(outputs) or inputs.intersection(outputs):
        parser.error("output names collide with input or each other")
    try:
        data=analyze(args.directory,args.game,rects=args.rects,preview=args.preview,motion_plane=args.motion_plane)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            for i,eye in enumerate(data["eyes"]):
                print("LR"[i],eye["frame0"]["fraction"],eye["frame1"]["fraction"],eye["diagnostic"])
                for key in ("static",eye.get("best"),eye.get("runnerUp")):
                    if key and "scores" in eye:
                        print(key,eye["scores"][key])
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0


if __name__=="__main__":
    sys.exit(main())
