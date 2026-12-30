"""Independent rectangle displacements exercising paired UE raw edge diagnostics."""
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np

from test_raw_motion import WORK, SIZE, RECTS, MP, ZP, encode, sidecars
from raw_pair import analyze, eye_report, timeline, SCALES


def pair(directory, codec="linear", multipliers=(1,1), sparse=True, shift=(8,-6), disparity=4):
    w,h=SIZE
    for stage in range(2):
        velocities=bytearray([255])*(MP*h)
        depths=bytearray([255])*(ZP*h)
        v=np.ndarray((h,w,4),"<u2",buffer=velocities,strides=(MP,8,2))
        z=np.ndarray((h,w),"<f4",buffer=depths,strides=(ZP,4))
        for eye,ox in enumerate((2,105)):
            mv=v[4:85,ox:ox+97]
            depth=z[4:85,ox:ox+97]
            mv[:]=0
            depth[:]=.05
            if not sparse:
                mv[...,:2]=32767
            # Camera sees slightly different positions in L and R. Each object
            # translates with fully known ground truth, independently of RG.
            x=23+disparity*eye
            y=19
            if stage==0:
                x+=int(shift[0]*multipliers[eye])
                y+=int(shift[1]*multipliers[eye])
            depth[y:y+42,x:x+44]=.54 if stage else .53
            mv[y:y+42,x:x+44,:2]=encode(*shift,codec)
        m,d=directory/f"rc-mv{stage}.raw",directory/f"rc-z{stage}.raw"
        m.write_bytes(velocities)
        d.write_bytes(depths)
        sidecars(m,d)


def trace(directory,offset=0):
    path=directory/"capture.log"
    rows=[]
    for i in range(2):
        for plane,serial in (("z",7),("mv",13)):
            frame=450+i+(offset if i==1 and plane=="z" else 0)
            rows.append(f"[test] RCVR_READ save plane={plane} sample={i} frame={frame} serial={serial} to=e0 hr=00000000")
    path.write_text("\n".join(rows)+"\n")
    return path


class PairChecks(unittest.TestCase):
    def setUp(self):
        WORK.mkdir(parents=True,exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)

    def test_scales_and_signs(self):
        log=trace(self.root)
        for codec in ("linear","gamma"):
            for k in SCALES:
                pair(self.root,codec,(k,k))
                data=analyze(self.root,"rc",rects=RECTS,trace=log)
                self.assertEqual(data["stereoEdgeCandidate"],f"{codec}:{k:+g}")
                self.assertTrue(data["timeline"]["adjacent"])
                self.assertFalse(data["verified"])
                self.assertIsNone(data["selectedCodec"])
                self.assertTrue(json.dumps(data,allow_nan=False))
                for eye in data["eyes"]:
                    self.assertGreater(eye["evidence"]["depth"]["bestScore"],.98)
                    self.assertEqual(eye["evidence"]["writeMask"]["candidate"],f"{codec}:{k:+g}")

    def test_dense_and_disagreement(self):
        pair(self.root,"gamma",sparse=False)
        data=analyze(self.root,"rc",rects=RECTS)
        self.assertEqual(data["stereoEdgeCandidate"],"gamma:+1")
        self.assertEqual(data["diagnostic"],"edge_evidence_timing_unconfirmed")
        self.assertIsNone(data["eyes"][0]["evidence"]["writeMask"]["candidate"])
        pair(self.root,"linear",(-1,1))
        data=analyze(self.root,"rc",rects=RECTS)
        self.assertIsNone(data["stereoEdgeCandidate"])
        self.assertEqual(data["diagnostic"],"eyes_disagree")
        pair(self.root,"linear",disparity=0)
        data=analyze(self.root,"rc",rects=RECTS)
        self.assertIsNone(data["stereoEdgeCandidate"])
        self.assertEqual(data["diagnostic"],"duplicate_eye_data")

    def test_explicit_depth_plane(self):
        pair(self.root,"gamma")
        log=trace(self.root)
        rows=log.read_text()
        for plane in ("zlate","zlast"):
            for i in (0,1):
                for ext in ("json","raw"):
                    f=self.root/f"rc-z{i}.{ext}"
                    (self.root/f"rc-{plane}{i}.{ext}").write_bytes(f.read_bytes())
            with self.assertRaises(ValueError):
                analyze(self.root,"rc",trace=log,rects=RECTS,depth_plane=plane)
            log.write_text(rows+rows.replace("plane=z ",f"plane={plane} ").replace("plane=mv ","plane=rgb "))
            data=analyze(self.root,"rc",trace=log,rects=RECTS,depth_plane=plane)
            self.assertEqual(data["stereoEdgeCandidate"],"gamma:+1")
            self.assertEqual(data["timeline"]["depthPlane"],plane)
        with self.assertRaises(ValueError):
            analyze(self.root,"rc",trace=log,rects=RECTS,depth_plane="unknown")

    def test_motion_plane_selection(self):
        pair(self.root,"gamma")
        log=trace(self.root)
        rows=log.read_text().replace("plane=mv ","plane=mvbase ")
        for i in (0,1):
            for ext in ("json","raw"):
                f=self.root/f"rc-mv{i}.{ext}"
                (self.root/f"rc-mvbase{i}.{ext}").write_bytes(f.read_bytes())
        with self.assertRaises(ValueError):
            analyze(self.root,"rc",trace=log,rects=RECTS,motion_plane="mvbase")
        log.write_text(rows)
        data=analyze(self.root,"rc",trace=log,rects=RECTS,motion_plane="mvbase")
        self.assertEqual(data["stereoEdgeCandidate"],"gamma:+1")
        self.assertEqual(data["timeline"]["motionPlane"],"mvbase")
        with self.assertRaises(ValueError):
            analyze(self.root,"rc",trace=log,rects=RECTS,motion_plane="mv")

    def test_empty_invalid_stationary(self):
        v=np.zeros((100,100,4),"<u2")
        z=np.zeros((100,100),"<f4")
        self.assertEqual(eye_report(v,v,z,z)["diagnostic"],"missing_written_velocity")
        v[25:75,25:75,:2]=encode(8,4,"gamma",100,100)
        self.assertEqual(eye_report(v,v,z,z)["diagnostic"],"empty_depth")
        z[:]=.03
        z[25:75,25:75]=.73
        self.assertEqual(eye_report(v,v,z,z)["diagnostic"],"unchanged_depth")
        z2=z.copy()
        z2[25:75,25:75]=.75
        self.assertIsNone(eye_report(v,v,z,z2)["depthCandidate"])
        z2[0,0]=float("nan")
        self.assertEqual(eye_report(v,v,z,z2)["diagnostic"],"invalid_depth")
        z2[:]=.05
        self.assertIsNone(eye_report(v,v,z,z2)["depthCandidate"])
        zero=v.copy()
        zero[25:75,25:75,:2]=32767
        self.assertEqual(eye_report(v,zero,z,z2)["diagnostic"],"no_moving_edges")

    def test_unrelated_frame_and_few_edges(self):
        pair(self.root,shift=(0,0))
        data=analyze(self.root,"rc",rects=RECTS)
        self.assertIsNone(data["stereoEdgeCandidate"])
        v=np.zeros((70,70,4),"<u2")
        v[34:36,34:36,:2]=encode(5,3,"linear",70,70)
        z=np.zeros((70,70),"<f4")
        z[34:36,34:36]=.6
        report=eye_report(np.roll(v,5,axis=1),v,np.roll(z,5,axis=1),z)
        self.assertEqual(report["diagnostic"],"insufficient_sites")
        v[:,:,:2]=32767
        v[24:48,24:48,:2]=encode(5,3,"linear",70,70)
        z[24:48,24:48]=.6
        self.assertIsNone(eye_report(v,v,np.full_like(z,.2),z)["depthCandidate"])

    def test_timing_and_metadata(self):
        pair(self.root)
        path=trace(self.root,offset=1)
        self.assertFalse(timeline(path)["adjacent"])
        result=analyze(self.root,"rc",rects=RECTS,trace=path)
        self.assertEqual(result["diagnostic"],"non_adjacent_or_misaligned_sources")
        path.write_text(path.read_text()*2)
        with self.assertRaises(ValueError):
            timeline(path)
        path.write_text("")
        with self.assertRaises(ValueError):
            timeline(path)
        (self.root/"rc-z1.json").unlink()
        with self.assertRaises(ValueError):
            analyze(self.root,"rc",rects=RECTS)


if __name__=="__main__":
    unittest.main()
