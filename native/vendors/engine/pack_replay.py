"""Build software QA input only. Never infer frame identity from file numbers."""
import argparse
import json
from pathlib import Path
import re
import numpy as np

def match(path, kinds):
    record = re.compile(r"RCVR_READ (record|signal|save) plane=(\w+) sample=(\d+) frame=(\d+) serial=(\d+) to=(\w+) hr=(\w+)")
    seen, offsets = {}, {}
    for action, plane, n, f, serial, target, hr in record.findall(path.read_text(errors="replace")):
        if plane not in kinds:
            continue
        key = (plane, int(f))
        stamp = (n, serial, target)
        if int(hr, 16) or stamp != seen.setdefault(key,stamp):
            raise ValueError(f"{plane} conflicting or failed read")
        offsets.setdefault(key, []).append(action)
    result = {}
    for (plane, f), steps in offsets.items():
        if steps != ["record","signal","save"]:
            raise ValueError(f"{plane} incomplete read")
        result.setdefault(f,{})[plane] = seen[plane,f][0]
    pairs = [f for f in result if len(result[f]) == len(kinds) and len(result.get(f+1,{})) == len(kinds)]
    if len(pairs) != 1:
        raise ValueError(f"Expected one adjacent pair containing all {kinds}, got {result}")
    f = pairs[0]
    return {f:result[f], f+1:result[f+1]}

def channel(u, n):
    exp = ((u >> n) & 31).astype(np.int32)
    if np.any(exp==31):
        raise ValueError("Nonfinite R11G11B10")
    frac = (u & ((1<<n)-1)).astype(np.float32)/(1<<n)
    return np.ldexp((exp!=0)+frac, np.maximum(exp,1)-15)

def background_fit(report,game,log,frames,depth,motion):
    """Strictly offline. Never use fitted poses as UE's live camera evidence."""
    fit = json.loads(report.read_text())
    timeline = fit["timeline"]
    source = Path(timeline["source"])
    if (fit["game"]!=game or fit["depthPlane"]!=depth or not fit["replayCandidate"] or
        not timeline["adjacent"] or timeline.get("motionPlane","mv")!=motion or
        not source.exists() or source.read_bytes()!=log.read_bytes()):
        raise ValueError("Fit was not obtained from this capture")
    for f,group in frames.items():
        for key,alias in ((motion,"mv"),(depth,"z")):
            if timeline["readouts"][alias+group[key]]["frame"]!=f:
                raise ValueError("Background and texture do not match")
    matrices = []
    for eye in fit["eyes"]:
        if eye["heldOut"]["fractionUnderQuarterPx"]<.98:
            raise ValueError("Camera fit quality")
        m = np.asarray(eye["clipToPrevious"],dtype=np.float64)
        inv = np.asarray(eye["previousToClip"],dtype=np.float64)
        if m.shape!=(4,4) or inv.shape!=(4,4) or not np.allclose(m@inv,np.eye(4),atol=.0002):
            raise ValueError("Invalid reprojection")
        matrices.append(m)
    if len(matrices)!=2:
        raise ValueError("Need both eyes")
    return matrices

def fill_background(mv,z,matrices):
    # Re-encode *only* pixels without sparse object motion for the replay.
    # This avoids using a fictitious stationary camera on static scenery.
    h,full = z.shape
    w = full//2
    for i,mat in enumerate(matrices):
        col = slice(w*i,w*(i+1))
        v = mv[:,col,:2]
        y,x = np.nonzero(v[:,:,0]==0)
        ndc = np.column_stack(((x+.5)*(2/w)-1,1-(y+.5)*(2/h),z[:,col][y,x],np.ones(len(y))))
        prev = ndc@mat
        if not (prev[:,3]>.0001).all():
            raise ValueError("Point behind previous camera")
        diff = ndc[:,:2] - prev[:,:2]/prev[:,3,None]
        code = np.rint(32767 + 65535*.2495*np.sign(diff)*np.sqrt(2*np.abs(diff)))
        if not ((code>0)&(code<=65535)).all():
            raise ValueError("Re-encoded background outside RG range")
        v[y,x,:] = code.astype(np.uint16)
        print("eye",i,"offline background",len(x),"points")

def pack(game, root, log, out, wh, color="rgb", depth="zlast", motion="mv", fit=None):
    rc = game == "rc"
    width,height,right,aw,ah = (1409,1585,1412,2824,1588) if rc else (2112,2376,2112,4224,2376)
    w,h = wh
    x = ((np.arange(w)+.5)*width/w).astype(int)
    x = np.concatenate([x,x+right])
    y = ((np.arange(h)+.5)*height/h).astype(int)
    parts = []
    matches = match(log, (color,depth,motion))
    matrices = background_fit(fit,game,log,matches,depth,motion) if fit else None
    for f, planes in matches.items():
        def sample(key, form, dtype, c, state):
            base = root / (game+"-"+key+planes[key])
            m = json.loads(base.with_suffix(".json").read_text())
            n = np.dtype(dtype).itemsize
            pitch = m["pitch"]
            if ((m["width"],m["height"],m["viewFormat"],m["dtype"],m["channels"],m["pixelBytes"],m["sourceState"])
                != (aw,ah,form,dtype,c,n*c,state) or m["plane"] or m["subresource"] or pitch < aw*n*c or pitch%256):
                raise ValueError(f"Unexpected layout: {base}")
            buf = np.memmap(base.with_suffix(".raw"),mode="r",dtype=np.uint8)
            if buf.size != pitch*ah:
                raise ValueError(f"Truncated {base}")
            a = np.ndarray((ah,aw,c),dtype,buffer=buf,strides=(pitch,c*n,n))
            return a[y[:,None],x[None,:]]
        z = sample(depth,20,"<f4",1,16)[:,:,0]
        mv = sample(motion,11,"<u2",4,4)
        if rc:
            rgb = sample(color,10,"<f2",4,4)[:,:,:3].astype(np.float32)
        else:
            u = sample(color,26,"<u4",1,4)[:,:,0]
            rgb = np.stack((channel(u,6),channel(u>>11,6),channel(u>>22,5)),axis=2)
        if not (np.isfinite(rgb).all() and (z>=0).all() and (z<=1).all()):
            raise ValueError("Invalid color/depth")
        for i in range(2):
            col = slice(w*i,w*(i+1))
            fill = (z[:,col]>0).mean()
            active = (mv[:,col,0]>0).mean()
            print(game, f, i, "z %.3f motion %.3f" % (fill,active))
            if fill < .45 or active < .001 or np.std(rgb[:,col]) < .0001:
                raise ValueError("Not enough scene content to exercise motion")
        if matrices and f==max(matches):
            fill_background(mv,z,matrices)
        # Tonemap a QA copy with fixed exposure, keeping original normalized
        # XY velocities. No headset settings, render resolution or files change.
        rgb = np.maximum(0,rgb)
        c = np.full((h,2*w,4),255,dtype=np.uint8)
        c[:,:,:3] = np.rint(((rgb/(1+rgb))**(1/2.2))*255).astype(np.uint8)
        parts.extend((c.tobytes(),z.tobytes(),mv.tobytes()))
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_bytes(b"".join(parts))
    print("Paired readbacks", matches, "offline XR replay",wh)

if __name__=="__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("game",choices=("rc","ub"))
    p.add_argument("root",type=Path)
    p.add_argument("log",type=Path)
    p.add_argument("out",type=Path)
    p.add_argument("--hd",action="store_true")
    p.add_argument("--color",choices=("rgb","rgblate"),default="rgb")
    p.add_argument("--depth",choices=("zlate","zlast"),default="zlast")
    p.add_argument("--motion",choices=("mv","mvbase"),default="mv")
    p.add_argument("--fit",type=Path,help="Offline measured background for frame two, matching log required")
    a = p.parse_args()
    pack(a.game,a.root,a.log,a.out,(1280,720) if a.hd else (384,256),a.color,a.depth,a.motion,a.fit)
