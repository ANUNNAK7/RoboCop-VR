"""Independent log-luminance reprojection check for two RGB/velocity/depth triples.

The matrices must be obtained without color information. Different resource
serials across colors are allowed (ping-pong). Frame tags must match exactly.
"""
import argparse
import json
from pathlib import Path
import re
import sys

import numpy as np

if __package__:
    from . import raw_motion as raw
    from . import raw_pair as pair
else:
    import raw_motion as raw
    import raw_pair as pair


def color_timing(path, name, frames):
    pattern=re.compile(r"RCVR_READ save plane=(rgb|rgblate) sample=(\d+) frame=(\d+) serial=(\d+) to=[0-9a-fA-F]+ hr=([0-9a-fA-F]+)")
    rows={}
    with Path(path).open("r",encoding="utf-8-sig",errors="replace") as log:
        for line in log:
            match=pattern.search(line)
            if not match or match[1]!=name:
                continue
            _,index,frame,serial,hr=match.groups()
            if (index not in ("0","1") or index in rows or int(hr,16) or not int(serial)
                    or frames["mv"+index]["frame"]!=int(frame)
                    or int(serial) in [frames[k+index]["serial"] for k in ("z","mv")]):
                raise ValueError(f"{path} inconsistent {name} row for sample {index}")
            rows[index]={"frame":int(frame),"serial":int(serial)}
    if set(rows)!={"0","1"}:
        raise ValueError(f"{path} missing color sample")
    return rows


def read_color(path,size):
    meta=path.with_suffix(".json")
    if meta.stat().st_size>65536:
        raise ValueError("oversized color sidecar")
    m=json.loads(meta.read_text(encoding="utf-8-sig"))
    fields=("width","height","pixelBytes","pitch","rowBytes","channels","resourceFormat",
            "viewFormat","copyFormat","plane","subresource")
    if not isinstance(m,dict) or any(type(m.get(k)) is not int for k in fields):
        raise ValueError("invalid color sidecar")
    w,h=size
    fmt=m["copyFormat"]
    expected={10:(8,4,"<f2"),26:(4,1,"<u4")}
    if ((m["width"],m["height"])!=size or m["resourceFormat"]!=fmt or m["viewFormat"]!=fmt
            or m["plane"] or m["subresource"]
            or expected.get(fmt)!=(m["pixelBytes"],m["channels"],m.get("dtype"))):
        raise ValueError("bad color shape or format")
    row=w*m["pixelBytes"]
    pitch=m["pitch"]
    if m["rowBytes"]!=row or not row<=pitch<=row+65536 or pitch%4 or path.stat().st_size!=h*pitch:
        raise ValueError("bad color pitch or length")
    scalar=np.dtype(m["dtype"]).itemsize
    memory=np.memmap(path,mode="r",dtype=np.uint8)
    data=np.ndarray((h,w,m["channels"]),dtype=m["dtype"],buffer=memory,
                    strides=(pitch,m["pixelBytes"],scalar))
    return fmt,data


def luminance(fmt,q):
    if fmt==10:
        a=.213*q[...,0].astype("f")+.715*q[...,1].astype("f")+.072*q[...,2].astype("f")
    elif fmt==26:
        # R11G11B10_FLOAT has no sign and the same five-bit exponent as half.
        # Expand six and five fraction bits to ten, keeping the sign clear.
        def f(v):
            return ((v&2047)<<4).astype("<u2").view("<f2").astype("f")
        q=q[...,0]
        a=.213*f(q)+.715*f(q>>11)+.072*f((q>>22)<<1)
    else:
        raise ValueError("unsupported color format")
    if not np.isfinite(a).all():
        raise ValueError("nonfinite eye luminance")
    a=np.log(np.maximum(a,0.)+.001)
    a[:,1:-1]=.25*a[:,:-2]+.5*a[:,1:-1]+.25*a[:,2:]
    a[1:-1]=.25*a[:-2]+.5*a[1:-1]+.25*a[2:]
    return a


def evaluate(a0,target,x,y,offset):
    u,v=x+offset[:,0],y+offset[:,1]
    i,j=np.floor(u).astype(int),np.floor(v).astype(int)
    du,dv=u-i,v-j
    pred=((a0[j,i]*(1-du)+a0[j,i+1]*du)*(1-dv)
          +(a0[j+1,i]*(1-du)+a0[j+1,i+1]*du)*dv)
    err=np.abs(pred-target)
    return {"median":float(np.median(err)),"meanClipped":float(np.minimum(err,1).mean())}


def measure(a0,a1,z,mv,active,codec,clip,delta,current):
    h,w=z.shape
    if a0.shape!=a1.shape or a1.shape!=z.shape or z.shape!=mv.shape[:2]:
        raise ValueError("planes do not match")
    if not np.isfinite(z).all() or z.min()<0 or z.max()>1:
        raise ValueError("invalid depth")
    if np.array_equal(a0,a1):
        return {"diagnostic":"identical_colors"}
    rg=mv[...,:2]
    selected=((rg>0)&(rg<65535)).all(axis=2) if active else (rg==0).all(axis=2)
    y,x=raw.sample((z>0)&selected)
    ok=(x>2)&(x<w-3)&(y>2)&(y<h-3)
    y,x=y[ok],x[ok]
    if len(y)<150:
        return {"diagnostic":"too_few_surfaces"}
    grad=np.hypot(a1[y,x+1]-a1[y,x-1],a1[y+1,x]-a1[y-1,x])
    keep=grad>=max(.04,np.percentile(grad,80))
    y,x=y[keep],x[keep]
    if active:
        v=raw.decode(mv[y,x,:2],w,h,codec)
    else:
        ndc=np.stack(((x+.5-current[0])*2/w-1.,1.-(y+.5-current[1])*2/h,z[y,x],np.ones(len(x))),1)
        projected=ndc@clip
        ok=projected[:,3]>.01
        y,x,ndc,projected=(a[ok] for a in (y,x,ndc,projected))
        v=(projected[:,:2]/projected[:,3:]-ndc[:,:2])*[w*.5,-h*.5]
    # Restrict to one common set where all candidates remain in the eye.
    keep=((np.linalg.norm(v+delta,axis=1)>.25)
          &(np.minimum(x,w-x)>np.abs(v[:,0])*2+3)
          &(np.minimum(y,h-y)>np.abs(v[:,1])*2+3))
    y,x,v=y[keep],x[keep],v[keep]
    if len(y)<150:
        return {"diagnostic":"insufficient_contrast_or_motion"}
    target=a1[y,x]
    scores={"static":evaluate(a0,target,x,y,v*0.),"rawNoDelta":evaluate(a0,target,x,y,v)}
    for key,factor in (("reverse",-1.),("half",.5),("full",1.),("double",2.),("deltaOnly",0.)):
        scores[key]=evaluate(a0,target,x,y,v*factor+delta)
    def loss(k):
        return scores[k]["meanClipped"]
    best,second=sorted(scores,key=loss)[:2]
    advantage=loss(second)-loss(best)
    enough=best=="full" and advantage>=max(.002,.04*loss(best))
    return {"test":len(y),"scores":scores,"best":best,"second":second,"margin":advantage,
            "diagnostic":"color_evidence_only" if enough else "inconclusive"}


def analyze(directory,game,*,background,trace,color_plane,codec):
    if color_plane not in ("rgb","rgblate") or codec not in raw.CODECS:
        raise ValueError("unknown plane or codec")
    bg=json.loads(Path(background).read_text(encoding="utf-8-sig"))
    if not bg.get("replayCandidate") or bg.get("game")!=game:
        raise ValueError("two background fits required")
    motion=bg["timeline"]["motionPlane"]
    depth=bg["depthPlane"]
    timing=pair.timeline(trace,depth,motion)
    if not timing["adjacent"] or timing["readouts"]!=bg["timeline"]["readouts"]:
        raise ValueError("background and trace do not match")
    color_rows=color_timing(trace,color_plane,timing["readouts"])
    planes,size,_=pair.read(directory,game,depth,motion)
    if list(size)!=bg["size"]:
        raise ValueError("atlas mismatch")
    crops=raw.geometry(game,size,[v for region in bg["rects"] for v in region])
    a,b=[read_color(Path(directory)/f"{game}-{color_plane}{i}.raw",size) for i in (0,1)]
    if a[0]!=b[0]:
        raise ValueError("color format changed")
    delta=np.asarray(bg["taaDeltaPx"])
    current=np.asarray(bg["currentPixelOffsetAssumed"])
    if any(v.shape!=(2,) or not np.isfinite(v).all() or np.max(np.abs(v))>2. for v in (delta,current)):
        raise ValueError("invalid offset")
    out={"timeline":timing,"colorFrames":color_rows,"color":color_plane,"eyes":[],"verified":False,
         "codecTested":codec,"metric":"absolute log luminance difference, 1-2-1 blur, high-gradient samples",
         "limitation":"Only these two frames. No color-space, latency, XR or live generation validation."}
    for i,(x,y,w,h) in enumerate(crops):
        sl=np.s_[y:y+h,x:x+w]
        clip=np.asarray(bg["eyes"][i]["clipToPrevious"])
        if clip.shape!=(4,4) or not np.isfinite(clip).all():
            raise ValueError("invalid clipToPrevious")
        a0,a1=[luminance(fmt,q[sl]) for fmt,q in (a,b)]
        z,mv=planes["z1"][sl],planes["mv1"][sl]
        out["eyes"].append({key:measure(a0,a1,z,mv,active,codec,clip,delta,current)
                            for key,active in (("zeroRG",False),("written",True))})
    ok=all(row["diagnostic"]=="color_evidence_only" for eye in out["eyes"] for row in eye.values())
    out["diagnostic"]="color_evidence_only" if ok else "inconclusive"
    return out


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    parser.add_argument("--directory",type=Path,required=True)
    parser.add_argument("--trace",type=Path,required=True)
    parser.add_argument("--background",type=Path,required=True)
    parser.add_argument("--color-plane",choices=("rgb","rgblate"),required=True)
    parser.add_argument("--codec",choices=raw.CODECS,required=True)
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if args.report:
        files={args.directory/f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate")
               for i in (0,1) for ext in ("json","raw")}
        files.update((args.trace,args.background))
        if args.report.resolve() in {p.resolve() for p in files}:
            parser.error("output would overwrite input")
    try:
        data=analyze(args.directory,args.game,background=args.background,trace=args.trace,
                     color_plane=args.color_plane,codec=args.codec)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,data["diagnostic"])
            for i,eye in enumerate(data["eyes"]):
                for key,row in eye.items():
                    print("LR"[i],key,row.get("test"),row["diagnostic"],
                          {k:round(v["meanClipped"],5) for k,v in row.get("scores",{}).items()})
        else:
            print(payload)
    except (OSError,KeyError,ValueError,TypeError,IndexError) as exc:
        parser.error(str(exc))
    return 0 if data["diagnostic"]=="color_evidence_only" else 3


if __name__=="__main__":
    sys.exit(main())
