"""Read-only camera diagnostic for the two recorded level, orthogonal scenes.

Does not infer a production near plane or a live temporal sample counter.
Requires matching Family and project logs, D32, UNORM motion and ReShade tags.
"""
import argparse
import json
import math
from pathlib import Path
import re
import sys

import numpy as np

if __package__:
    from . import raw_background as camera
    from . import raw_disparity as stereo
    from . import raw_motion as raw
    from . import raw_pair as pair
else:
    import raw_background as camera
    import raw_disparity as stereo
    import raw_motion as raw
    import raw_pair as pair


def only(log,pattern,name):
    values=set(re.findall(pattern,log))
    if len(values)!=1:
        raise ValueError(f"{name} missing or ambiguous")
    return values.pop()


def log_inputs(project,gameplay):
    a=Path(project).read_text(encoding="utf-8-sig",errors="replace")
    b=Path(gameplay).read_text(encoding="utf-8-sig",errors="replace")
    map_a=only(a,r"\[CAL99\] ready .*?world=World (\S+)","calibration map")
    map_b=only(b,r"\[RCVR2\] FAMILY engine views captures=0 .*?World (\S+)","Family map")
    if map_a!=map_b:
        raise ValueError("project and Family map differ")
    eye=float(only(a,r"\[CAL99\] EyeOffset=([\d.]+)\b","EyeOffset"))
    fov=float(only(a,r"\[CAL99\] FOV=([\d.]+)\b","FOV"))
    override=float(only(a,r"\[BENCH99\] r\.StereoEmulationFOV=([-\d.]+)","FOV override"))
    if not (.01<eye<.08 and 20.<fov<160.) or override:
        raise ValueError("unexpected project settings or FOV override")
    version=only(b,r"Using engine version: ([\d.]+)","engine version")
    pos=only(b,r"\[RCVR2\] CAMERA \S+ ([-.\d]+) ([-.\d]+) ([-.\d]+) P[-.\d]+ Y[-.\d]+ R[-.\d]+ F([.\d]+)","opening camera")
    eye_row=only(b,r"\[RCVR2\] PAIR id=(\d+) L=([-.\d ]+) R=([-.\d ]+) F=([.\d]+)","opening host pair")
    l,r=([float(s) for s in row.split()] for row in eye_row[1:3])
    if len(l)!=3 or len(r)!=3 or not all(np.isfinite(l+r)):
        raise ValueError("invalid eye positions")
    return {"projectLog":str(project),"gameplayLog":str(gameplay),"map":map_b,
            "engineVersion":version,"eyeOffsetMetres":eye,"projectFovX":fov,
            "projectCVarFov":override,"hostFovX":float(eye_row[-1]),"hostFirstPacket":int(eye_row[0]),
            "hostFirstBaselineUU":math.dist(l,r),"openingCameraZ":float(pos[2]),
            "openingFlatFov":float(pos[-1]),
            "cameraRows":[int(x) for x in re.findall(r"FAMILY camera frame=(\d+)",b)],
            "warning":"Project settings are from a separate session. The first PAIR describes the host request, not the UE output."}


def halton(i,base):
    value=0.
    f=1./base
    while i:
        value+=i%base*f
        i//=base
        f/=base
    return value-.5


def host_check(host,fov):
    log=Path(host).read_text(encoding="utf-8-sig",errors="replace")
    if "FAMILY UE viewport, no SceneCapture" not in log:
        raise ValueError("not a Family viewport")
    matches=re.findall(r"FAMILY source=(\d+)x(\d+) format=",log)
    if not matches:
        raise ValueError("Family surface missing")
    atlas_w,atlas_h=map(int,matches[-1])
    w=atlas_w//2
    expected=math.radians(1.)*.5*w/math.tan(math.radians(fov/2.))
    lines=re.findall(r"OPTICS eye=([LR]) crop=(\d+)x(\d+) projection_ppd_x=([\d.]+)",log)
    final=[(eye,int(cw),int(ch),float(ppd)) for eye,cw,ch,ppd in lines if int(cw)==w]
    h=atlas_h-round(.026*atlas_h)
    if (atlas_w%2 or min(w,h)<1 or {row[0] for row in final}!={"L","R"}
            or any(ch!=h or abs(ppd-expected)>.0051 for _,_,ch,ppd in final)):
        raise ValueError("host crop or horizontal projection mismatch")
    return {"source":str(host),"surface":[atlas_w,atlas_h],"crop":[w,h],
            "expectedCenterPPDX":expected,"reportedCenterPPDX":final[-1][-1]}


def temporal_hypothesis(offsets):
    a=np.asarray(offsets)
    if a.shape!=(2,2,2) or not np.isfinite(a).all():
        return None
    ranked=[]
    for n in range(1,65):
        predicted=np.array([[halton(i,b) for b in (2,3)] for i in (n,n+1)])
        ranked.append((float(np.abs(a-predicted[:,None,:]).max()),n,predicted))
    (loss,n,values),(second,_,_)=sorted(ranked,key=lambda item:item[0])[:2]
    if loss>.025 or second-loss<.035:
        return None
    return {"oldOneBased":n,"currentOneBased":n+1,"oldPx":values[0].tolist(),
            "currentPx":values[1].tolist(),"deltaPx":(values[0]-values[1]).tolist(),
            "maxResidualPx":loss,"runnerUpMaxResidualPx":second,
            "warning":"Consecutive Halton(2,3) candidates 1..64 only. No temporal phase or restart proven."}


def wall_vanishing(x,z,gx,valid,fx):
    # For a vertical plane viewed level, reciprocal depth is a line in x.
    # Many parallel planes, even at different distances, share its zero.
    indices=np.flatnonzero(valid)
    if len(indices)<2048:
        return None
    v=x[indices]-z[indices]/gx[indices]
    angles=np.degrees(np.arctan2(v,fx))
    hist,bins=np.histogram(angles,bins=np.linspace(-90.,90.,9001))
    candidates=[]
    for _ in range(2):
        peak=int(hist.argmax())
        centre=.5*(bins[peak]+bins[peak+1])
        subset=np.abs(angles-centre)<.065
        if subset.sum()<1024 or np.ptp(x[indices[subset]])<80:
            return None
        candidates.append(float(np.median(v[subset])))
        hist[np.abs(bins[:-1]-centre)<1.]=0
    a,b=candidates
    # Orthogonal walls give (a-c)(b-c)=-fx^2, c is optical centre
    # relative to the nominal centre. Reject a second plausible root.
    if min(a,b)>=-1 or max(a,b)<=1 or abs(a-b)<2*fx:
        return None
    roots=np.roots((1.,-a-b,a*b+fx*fx))
    allowed=[float(r.real) for r in roots if abs(r.imag)<1.e-6 and abs(r.real)<.65]
    if len(allowed)!=1:
        return None
    bounds=[math.sqrt(-(a-c)*(b-c)) for c in (-.5,.5)]
    if not min(bounds)<=fx<=max(bounds):
        return None
    return {"vanishingX":candidates,"fxIfCentered":math.sqrt(-a*b),
            "fxRangeForHalfPixelShift":[min(bounds),max(bounds)],"xShiftIfFamily":allowed[0]}


def floor_plane(y,z,gy,valid,fy,near):
    if valid.sum()<1024:
        return None
    heights=near/(fy*gy[valid])
    shifts=y[valid]-z[valid]/gy[valid]
    # Require a dominant plane. Distinct floors, head tilt and non-level
    # scenes are explicit reasons to withhold this diagnostic.
    centre=float(np.median(heights))
    good=np.abs(heights-centre)<.001*abs(centre)
    if good.mean()<.7 or np.ptp(y[valid][good])<80:
        return None
    residual=shifts[good]
    shift=float(np.median(residual))
    if abs(shift)>.55 or np.percentile(np.abs(residual-shift),90)>.06:
        return None
    return {"samples":int(good.sum()),"yShiftIfLevel":shift,"distanceIfAssumed":centre}


def plane_check(z,mv,fx,fy,near):
    if min(z.shape)<128 or not np.isfinite(z).all() or z.min()<0 or z.max()>1:
        raise ValueError("invalid depth plane")
    y,x=raw.sample((z>0)&(mv[...,0]==0)&(mv[...,1]==0))
    keep=(x>=5)&(x<z.shape[1]-5)&(y>=5)&(y<z.shape[0]-5)
    y,x=y[keep],x[keep]
    a=z[y,x].astype(float)
    l,r,t,b=(p.astype(float) for p in (z[y,x-5],z[y,x+5],z[y-5,x],z[y+5,x]))
    gx,gy=(r-l)*.1,(b-t)*.1
    grad=np.hypot(gx,gy)
    valid=(grad>a*1.e-5)&(grad<a*.02)&(np.abs(l+r-2*a)+np.abs(t+b-2*a)<.04*grad)
    vertical=valid&(np.abs(gy)<np.abs(gx)*.001)
    horizontal=valid&(np.abs(gx)<np.abs(gy)*.001)
    walls=wall_vanishing(x+.5-z.shape[1]*.5,a,gx,vertical,fx)
    floor=floor_plane(y+.5-z.shape[0]*.5,a,gy,horizontal&(gy>0),fy,near)
    ceiling=floor_plane(y+.5-z.shape[0]*.5,a,gy,horizontal&(gy<0),fy,near)
    out={"walls":walls,"floor":floor,"ceiling":ceiling}
    if floor and ceiling:
        out["roomHeightIfAssumed"]=floor["distanceIfAssumed"]-ceiling["distanceIfAssumed"]
    if walls and floor:
        out["offsetPx"]=[walls["xShiftIfFamily"],floor["yShiftIfLevel"]]
    return out


def analyze(directory,game,*,trace,project,gameplay,host,depth_plane,motion_plane,
            reference_near_cm=None,rects=None):
    info=log_inputs(project,gameplay)
    timing=pair.timeline(trace,depth_plane,motion_plane)
    data,size,_=pair.read(directory,game,depth_plane,motion_plane)
    crops=raw.geometry(game,size,rects)
    w,h=crops[0][2:]
    fx,fy=camera.lens(game,w,h)
    fov=math.degrees(2*math.atan(w/(2*fx)))
    base_metres=info["eyeOffsetMetres"]*2
    baseline=base_metres*100.
    report={"game":game,"timeline":timing,"inputs":info,"diagnostic":"inconclusive",
            "verified":False,"engineNearUU":None,"worldToMeters":None,"directProjectionRead":False,
            "projection":{"width":w,"height":h,"fx":fx,"fy":fy,"sx":2*fx/w,"sy":2*fy/h,"fovX":fov},
            "warning":"No direct projection read. Physical distances assume the fake device applies its reported offset, perpendicular level walls and Family intrinsics."}
    if not timing["adjacent"]:
        report["diagnostic"]="bad_timeline"
        return report
    if (abs(fov-info["projectFovX"])>.01 or abs(fov-info["hostFovX"])>.01
            or abs(info["hostFirstBaselineUU"]-baseline)>.003):
        report["diagnostic"]="project_family_disagreement"
        return report
    report["host"]=host_check(host,fov)
    slices=[np.s_[y:y+h,x:x+w] for x,y,w,h in crops]
    measures=[]
    for i in (0,1):
        for eye,sl in enumerate(slices):
            motion=data[f"mv{i}"][sl]
            z=data[f"z{i}"]
            zero=(motion[...,0]==0)&(motion[...,1]==0)
            trial=stereo.measure(z[sl],z[slices[1-eye]],zero,1 if eye else -1,fx,baseline)
            if trial["nearCmIfAssumed"] is None:
                report["diagnostic"]="unreliable_stereo_scale"
                return report
            measures.append(trial["disparityPerDeviceZ"])
    if max(measures)/min(measures)>1.005:
        report["diagnostic"]="inconsistent_depth_scales"
        return report
    n=fx*base_metres/float(np.median(measures))
    report.update(disparityPerDeviceZ=measures,nearMetresIfAssumed=n,
                  equivalents=[{"worldToMeters":w,"baselineUU":w*base_metres,"nearUU":w*n}
                               for w in (85.,100.,1./n)])
    reference=n*100. if reference_near_cm is None else float(reference_near_cm)
    if not .01<=reference<=100.:
        raise ValueError("invalid vertical distance reference")
    frames=[]
    for i in (0,1):
        frame=[]
        for sl in slices:
            frame.append(plane_check(data[f"z{i}"][sl],data[f"mv{i}"][sl],fx,fy,reference))
        frames.append(frame)
    report["geometryAtReferenceNearCm"]=reference
    report["frames"]=frames
    if any("offsetPx" not in eye for frame in frames for eye in frame):
        report["diagnostic"]="room_geometry_inconclusive"
        return report
    offsets=[[eye["offsetPx"] for eye in frame] for frame in frames]
    report["haltonHypothesis"]=temporal_hypothesis(offsets)
    if report["haltonHypothesis"]:
        delta=report["haltonHypothesis"]["deltaPx"]
        current=report["haltonHypothesis"]["currentPx"]
        # A yaw-only sequence is weak in fy. Fit independent extrinsics
        # under each hypothesis to expose this ambiguity in the report.
        flat=.5*w/math.tan(math.radians(info["openingFlatFov"]*.5))
        lens_controls={}
        for key,x_f,y_f in (("family",fx,fy),("flatX",flat,fy),("alternativeY",fx,.5*h)):
            scores=[]
            for sl in slices:
                args=[data[k][sl] for k in ("mv1","z0","z1")]
                result=camera.measure(*args,x_f,y_f,reference,delta,current)
                scores.append(result.get("heldOut"))
            lens_controls[key]={"fx":x_f,"fy":y_f,"heldOut":scores}
        report["lensControls"]=lens_controls
        if any(not entry or entry["fractionUnderQuarterPx"]<.90
               for entry in lens_controls["family"]["heldOut"]):
            report["diagnostic"]="weak_motion_fit"
            return report
        report["diagnostic"]="offline_consistency_only"
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game",choices=("rc","ub"),required=True)
    for name in ("directory","trace","project","gameplay","host"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--motion-plane",choices=("mv","mvbase"),default="mv")
    parser.add_argument("--depth-plane",choices=("z","zlate","zlast"),required=True)
    parser.add_argument("--reference-near-cm",type=float,help="only for scaling reported room dimensions")
    parser.add_argument("--rects",type=int,nargs=8)
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if args.report:
        files={args.directory/f"{args.game}-{k}{i}.{ext}" for k in ("mv","mvbase","z","zlate","zlast","rgb","rgblate")
               for i in (0,1) for ext in ("json","raw")}
        files.update((args.trace,args.project,args.gameplay,args.host))
        if args.report.resolve() in {p.resolve() for p in files}:
            parser.error("output would overwrite input")
    try:
        kwargs=vars(args).copy()
        report=kwargs.pop("report")
        data=analyze(**kwargs)
        payload=json.dumps(data,indent=2,allow_nan=False)
        if report:
            report.write_text(payload+"\n",encoding="utf-8")
            print(args.game,data["diagnostic"],data.get("nearMetresIfAssumed"))
            print(data.get("haltonHypothesis"))
        else:
            print(payload)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))
    return 0 if data["diagnostic"]=="offline_consistency_only" else 3


if __name__=="__main__":
    sys.exit(main())
