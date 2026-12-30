"""Offline reverse-Z camera fit for replay of a single adjacent capture pair.

Input is cropped to each eye. Only zero-RG, smooth depth surfaces are fitted.
The RGB pass and actual game matrices are not certified by this estimator.
"""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

if __package__:
    from . import raw_depth as depth
    from . import raw_motion as raw
    from . import raw_pair as pair
else:
    import raw_depth as depth
    import raw_motion as raw
    import raw_pair as pair


def lens(game, w, h):
    # family_optics.hpp. UB models share this vertical scale for 8:9 eyes.
    if game=="rc":
        sx=1./np.tan(np.deg2rad(50.))
        return .5*w*sx,.5*h*sx*4./3.
    return .5*w,.5*w


def rotation(rot):
    x,y,z=rot
    theta=max(float(np.linalg.norm(rot)),1.e-12)
    k=np.array([[0.,-z,y],[z,0.,-x],[-y,x,0.]])/theta
    return np.eye(3)+np.sin(theta)*k+(1.-np.cos(theta))*(k@k)


def matrices(pose,w,h,fx,fy,near):
    # Solver uses column vectors with image Y down. The exported matrices
    # use UE row vectors with camera Y up as in optics/family.hpp.
    flip=np.diag([1.,-1.,1.])
    change=np.eye(4)
    change[:3,:3]=flip@rotation(pose[:3]).T@flip
    change[3,:3]=flip@pose[3:]*near
    proj=np.array([[2*fx/w,0.,0.,0.],[0.,2*fy/h,0.,0.],[0.,0.,0.,1.],[0.,0.,near,0.]])
    inv=np.linalg.inv(proj)
    to_prev=inv@change@proj
    return {name:m.astype(np.float32).tolist() for name,m in (
        ("viewToClip",proj),("clipToView",inv),("clipToPrevious",to_prev),
        ("previousToClip",np.linalg.inv(to_prev)))}


def sites(mv,z):
    y,x=raw.sample((z>0)&(mv[...,0]==0)&(mv[...,1]==0))
    keep=(y>0)&(x>0)&(x<z.shape[1]-1)&(y<z.shape[0]-1)
    y,x=y[keep],x[keep]
    a=z[y,x].astype(float)
    b,c=z[y,x-1],z[y,x+1]
    l,u=z[y-1,x],z[y+1,x]
    g=.5*np.hypot(b-c,l-u)
    curve=np.abs(b+c-2*a)+np.abs(l+u-2*a)
    keep=(g>a*1.e-5)&(g<a*.02)&(curve<.04*g)
    x,y,a,g=[arr[keep] for arr in (x,y,a,g)]
    if len(x)>40000:
        idx=((np.arange(40000)+.5)*len(x)/40000).astype(int)
        x,y,a,g=[arr[idx] for arr in (x,y,a,g)]
    train=(x//32+y//32)%2==0
    return x,y,a,g,train


def solve(z0,x,y,a,g,fx,fy,delta,current):
    h,w=z0.shape
    p=np.stack(((x+.5-.5*w-current[0])/fx,(y+.5-.5*h-current[1])/fy,np.ones(len(x))),1)
    pose=np.zeros(6)
    for it in range(13):
        R=rotation(pose[:3])
        q=p@R.T+a[:,None]*pose[3:]
        if np.min(q[:,2])<.1:
            return None
        dp=a/q[:,2]
        u,v=q[:,0]/q[:,2],q[:,1]/q[:,2]
        ru=u*fx+.5*w-.5+current[0]+delta[0]
        rv=v*fy+.5*h-.5+current[1]+delta[1]
        err,sx,sy=depth.residual(z0,ru,rv,dp,g)
        n=np.stack((sx*fx,sy*fy,(-sx*fx*u-sy*fy*v+dp/g)),1)/q[:,2:3]
        jac=np.concatenate((np.cross(q,n),n*a[:,None]),axis=1)
        valid=(np.abs(err)<25.)&(np.hypot(sx,sy)<3.)
        if valid.sum()<256:
            return None
        J=jac[valid]
        weight=1./(1.+(err[valid]/(.8 if it<3 else .25))**2)
        normal=(J.T*weight)@J
        scale=np.sqrt(np.maximum(np.diag(normal),1.e-25))
        if np.linalg.cond(normal/np.outer(scale,scale))>1.e7:
            return None
        step=np.linalg.solve(normal,(J.T*weight)@err[valid])
        pose-=step
        if not np.isfinite(pose).all() or np.linalg.norm(pose[:3])>.25 or np.linalg.norm(pose[3:])>100.:
            return None
        if np.max(np.abs(step))<1.e-8:
            break
    return pose


def score(z0,x,y,a,g,clip,delta,current):
    # Test the *exported float matrix*, independently of the train solver.
    h,w=z0.shape
    ndc=np.stack(((x+.5-current[0])*2/w-1.,1.-(y+.5-current[1])*2/h,a,np.ones(len(x))),1)
    pred=ndc@np.asarray(clip)
    keep=pred[:,3]>.01
    pred=pred/np.where(keep,pred[:,3],1.)[:,None]
    u=(pred[:,0]+1.)*w*.5-.5+current[0]+delta[0]
    v=(1.-pred[:,1])*h*.5-.5+current[1]+delta[1]
    err=np.abs(depth.residual(z0,u,v,pred[:,2],g)[0])
    err[~keep]=np.inf
    return {"medianPx":float(np.median(np.minimum(err,1.e6))),
            "meanClipped2px":float(np.minimum(err,2.).mean()),
            "fractionUnderQuarterPx":float((err<.25).mean()),
            "outsideEye":int((~np.isfinite(err)).sum())}


def measure(mv,z0,z1,fx,fy,near,delta,current):
    out={"diagnostic":"insufficient_zeroRG_support"}
    if z0.shape!=z1.shape or z1.shape!=mv.shape[:2]:
        raise ValueError("unmatched planes")
    if any((not np.isfinite(a).all() or a.min()<0 or a.max()>1) for a in (z0,z1)):
        return {**out,"diagnostic":"invalid_depth"}
    if np.array_equal(z0,z1):
        return {**out,"diagnostic":"duplicate_depth"}
    x,y,a,g,train=sites(mv,z1)
    tiles=(x//32)+(z1.shape[1]//32+1)*(y//32)
    out.update(train=int(train.sum()),test=int((~train).sum()),
               trainTiles=len(np.unique(tiles[train])),testTiles=len(np.unique(tiles[~train])))
    if min(out["train"],out["test"])<256 or min(out["trainTiles"],out["testTiles"])<6:
        return out
    pose=solve(z0,x[train],y[train],a[train],g[train],fx,fy,delta,current)
    if pose is None:
        return {**out,"diagnostic":"ill_conditioned_or_large_motion"}
    mats=matrices(pose,z1.shape[1],z1.shape[0],fx,fy,near)
    out.update(rotationImageDegrees=np.rad2deg(pose[:3]).tolist(),
               translationImageCmIfAssumed=(pose[3:]*near).tolist())
    test=[arr[~train] for arr in (x,y,a,g)]
    out["identity"]=score(z0,*test,np.eye(4),(0.,0.),current)
    out["deltaOnly"]=score(z0,*test,np.eye(4),delta,current)
    out["heldOut"]=fit=score(z0,*test,mats["clipToPrevious"],delta,current)
    if fit["medianPx"]>.15 or fit["fractionUnderQuarterPx"]<.60:
        return {**out,"diagnostic":"inconclusive"}
    base=out["deltaOnly"]
    if base["meanClipped2px"]-fit["meanClipped2px"]<.05:
        return {**out,"diagnostic":"motion_indistinguishable"}
    return {**out,**mats,"diagnostic":"replay_fit_only"}


def analyze(directory,game,*,depth_plane,near,baseline,delta,current,trace=None,rects=None,motion_plane="mv"):
    if (not (.01<=near<=100 and .01<=baseline<=100)
            or not all(abs(v)<=1. for v in current)
            or not all(abs(v)<=2. for v in delta)):
        raise ValueError("invalid projection or image offset")
    planes,size,_=pair.read(directory,game,depth_plane,motion_plane)
    crops=raw.geometry(game,size,rects)
    w,h=crops[0][2:]
    fx,fy=lens(game,w,h)
    timing=pair.timeline(trace,depth_plane,motion_plane)
    out={"game":game,"depthPlane":depth_plane,"size":size,"rects":crops,"timeline":timing,
         "verified":False,"replayCandidate":False,"eyes":[],"diagnostic":"inconclusive",
         "assumptions":{"baselineCm":baseline,"nearCm":near,"fxPixels":fx,"fyPixels":fy,
                        "model":"parallel Family, common principal point, infinite reversed Z"},
         "currentPixelOffsetAssumed":list(current),"taaDeltaPx":list(delta),
         "offsetConvention":"old minus current image offsets in source pixels, right and down positive",
         "matrixConvention":"unjittered row vectors, clip Y up, reverse-Z, 4x4 float rows, centimetres",
         "metric":"depth residual divided by gradient magnitude, held-out 32x32 tiles with zero RG",
         "limitation":"Fitted to depth. No absolute TAA offsets, RGB sync, engine constants or FG certification."}
    if timing["adjacent"] is False:
        out["diagnostic"]="non_adjacent_or_misaligned_sources"
        return out
    for x,y,w,h in crops:
        sl=np.s_[y:y+h,x:x+w]
        eye=measure(*(planes[k][sl] for k in ("mv1","z0","z1")),fx,fy,near,delta,current)
        out["eyes"].append(eye)
    if all("clipToPrevious" in eye for eye in out["eyes"]):
        left,right=out["eyes"]
        b=np.array([baseline,0.,0.])
        ra,rb=(np.asarray(eye["rotationImageDegrees"]) for eye in out["eyes"])
        ta,tb=(np.asarray(eye["translationImageCmIfAssumed"]) for eye in out["eyes"])
        angle=float(np.linalg.norm(ra-rb))
        translation=float(np.linalg.norm(ta+rotation(np.deg2rad(ra))@b-b-tb))
        out.update(rotationDisagreementDegrees=angle,translationDisagreementCmIfAssumed=translation)
        regions=[np.s_[y:y+h,x:x+w] for x,y,w,h in crops]
        same=any(np.array_equal(planes[k][regions[0]],planes[k][regions[1]]) for k in ("z0","z1"))
        if same or angle>.02 or translation>.05:
            out["diagnostic"]="inconsistent_eyes"
        elif not timing["adjacent"]:
            out["diagnostic"]="timing_unconfirmed"
        else:
            out.update(replayCandidate=True,diagnostic="replay_fit_only")
    if not out["replayCandidate"]:
        for eye in out["eyes"]:
            for name in ("viewToClip","clipToView","clipToPrevious","previousToClip"):
                eye.pop(name,None)
    return out


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    parser.add_argument("--directory",type=Path,required=True)
    parser.add_argument("--trace",type=Path,required=True)
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--depth-plane",choices=("z","zlate","zlast"),required=True)
    parser.add_argument("--rects",type=int,nargs=8)
    parser.add_argument("--report",type=Path)
    parser.add_argument("--baseline-cm",type=float,required=True)
    parser.add_argument("--near-cm",type=float,required=True)
    parser.add_argument("--delta-px",type=float,nargs=2,required=True)
    parser.add_argument("--current-px",type=float,nargs=2,required=True)
    args=parser.parse_args()
    if args.report:
        files={args.directory/f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate")
               for i in (0,1) for ext in ("json","raw")}
        files.add(args.trace)
        if args.report.resolve() in {p.resolve() for p in files}:
            parser.error("output would overwrite input")
    try:
        data=analyze(args.directory,args.game,trace=args.trace,depth_plane=args.depth_plane,motion_plane=args.motion_plane,rects=args.rects,
                     baseline=args.baseline_cm,near=args.near_cm,delta=args.delta_px,current=args.current_px)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if args.report:
            args.report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,data["diagnostic"],data.get("rotationDisagreementDegrees"),
                  data.get("translationDisagreementCmIfAssumed"))
            for eye,row in zip("LR",data["eyes"]):
                print(eye,row["diagnostic"],row.get("heldOut"))
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0 if data["replayCandidate"] else 3


if __name__=="__main__":
    sys.exit(main())
