"""Independent calibration fixtures. No game API or graphics access."""
from pathlib import Path
import tempfile
import unittest

import numpy as np
from test_raw_motion import WORK
from raw_calibration import host_check,log_inputs,plane_check,temporal_hypothesis


class CalibrationTests(unittest.TestCase):
    def test_host_gate(self):
        WORK.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            path=Path(tmp)/"host.txt"
            body=("FAMILY UE viewport, no SceneCapture, WGC disabled\n"
                  "FAMILY source=4224x2376 format=24\n"
                  "OPTICS eye=L crop=2112x2314 projection_ppd_x=18.43\n"
                  "OPTICS eye=R crop=2112x2314 projection_ppd_x=18.43\n")
            path.write_text(body)
            self.assertEqual(host_check(path,90.)["crop"],[2112,2314])
            with self.assertRaises(ValueError):
                host_check(path,100.)
            path.write_text(body.replace("eye=L","eye=R"))
            with self.assertRaises(ValueError):
                host_check(path,90.)
            path.write_text(body.replace("2314","2304"))
            with self.assertRaises(ValueError):
                host_check(path,90.)

    def test_halton_and_phase_conflicts(self):
        old=[.03125,23/54]
        current=[-.21875,-23/54]
        result=temporal_hypothesis([[old,old],[current,current]])
        self.assertEqual(result["oldOneBased"],17)
        np.testing.assert_allclose(result["deltaPx"],[.25,23/27])
        self.assertIsNone(temporal_hypothesis([[old,old],[current,old]]))
        self.assertIsNone(temporal_hypothesis([[old,old],[old,old]]))

    def test_room_shapes_and_missing_geometry(self):
        h,w=768,560
        fx,fy,near=280.,330.,.95
        y,x=np.indices((h,w),dtype=float)
        u,v=x+.5-w/2+.25,y+.5-h/2-1./6
        # The two coincident walls are orthogonal with vanishing points
        # +.5*fx and -2*fx. Floor and ceiling are 300 units apart.
        z=np.maximum(.003*(1-u/(.5*fx)),.003*(1+u/(2*fx)))
        z=np.maximum(z,np.maximum(v*near/(fy*130),-v*near/(fy*170))).astype("<f4")
        mv=np.zeros((*z.shape,4),"<u2")
        result=plane_check(z,mv,fx,fy,near)
        np.testing.assert_allclose(result["offsetPx"],[-.25,1./6],atol=.01)
        self.assertAlmostEqual(result["roomHeightIfAssumed"],300.,delta=.01)
        # Uniform scaling is unobservable. Pixel offsets remain fixed.
        scaled=plane_check(z,mv,fx,fy,near*2)
        np.testing.assert_allclose(scaled["offsetPx"],result["offsetPx"],atol=1.e-6)
        self.assertAlmostEqual(scaled["roomHeightIfAssumed"],600.,delta=.02)
        self.assertNotIn("offsetPx",plane_check(z,mv,fx*1.1,fy,near))
        self.assertNotIn("offsetPx",plane_check(np.ones_like(z),mv,fx,fy,near))
        self.assertNotIn("offsetPx",plane_check(z,mv+1,fx,fy,near))

    def test_log_gates(self):
        WORK.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            project=Path(tmp)/"project.log"
            game=Path(tmp)/"game.log"
            project.write_text("[CAL99] ready squares=10 world=World testMap\n"
                               "[CAL99] FOV=100.0\n[CAL99] EyeOffset=0.032\n"
                               "[BENCH99] r.StereoEmulationFOV=0.0\n")
            body=("Using engine version: 5.2\n"
                  "[RCVR2] CAMERA pawn 0.0 -0.02 177 P0.00 Y0.00 R0.00 F80.0\n"
                  "[RCVR2] FAMILY engine views captures=0 viewport World testMap\n"
                  "[RCVR2] PAIR id=17 L=0 -3.2 177 R=0 3.2 177 F=100.0\n")
            game.write_text(body)
            info=log_inputs(project,game)
            self.assertAlmostEqual(info["hostFirstBaselineUU"],6.4)
            self.assertEqual(info["openingFlatFov"],80.)
            self.assertEqual(info["projectFovX"],100.)
            game.write_text(body.replace("testMap","anotherMap"))
            with self.assertRaises(ValueError):
                log_inputs(project,game)
            game.write_text(body.replace("PAIR id","OTHER id"))
            with self.assertRaises(ValueError):
                log_inputs(project,game)


if __name__=="__main__":
    unittest.main()
