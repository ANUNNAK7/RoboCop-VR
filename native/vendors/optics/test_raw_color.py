"""Synthetic paired color checks with explicit motion and temporal offset."""
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from test_raw_motion import WORK,encode
from raw_color import color_timing,luminance,measure,read_color


class ColorTests(unittest.TestCase):
    def setUp(self):
        WORK.mkdir(parents=True,exist_ok=True)
        temp=tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(temp.cleanup)
        self.root=Path(temp.name)

    def test_packed_floats_pitch_and_bad_lengths(self):
        path=self.root/"rgb.raw"
        # Packed 1, .5, .25, each a power of two with zero mantissa.
        packed=(15<<6)|((14<<6)<<11)|((13<<5)<<22)
        w,h=155,113
        data=np.full((h,w+7),0xffffffff,dtype="<u4")
        data[:,:w]=packed
        path.write_bytes(data.tobytes())
        meta=dict(width=w,height=h,pitch=(w+7)*4,rowBytes=w*4,pixelBytes=4,channels=1,
                  dtype="<u4",resourceFormat=26,viewFormat=26,copyFormat=26,plane=0,subresource=0)
        path.with_suffix(".json").write_text(json.dumps(meta))
        fmt,q=read_color(path,(w,h))
        self.assertEqual(fmt,26)
        a=luminance(fmt,q)
        b=luminance(10,np.broadcast_to(np.array([1.,.5,.25,1.],"<f2"),(h,w,4)))
        np.testing.assert_array_equal(a,b)
        del q
        meta["pitch"]-=4
        path.with_suffix(".json").write_text(json.dumps(meta))
        with self.assertRaises(ValueError):
            read_color(path,(w,h))
        with self.assertRaises(ValueError):
            luminance(26,np.full((10,20,1),0xffffffff,dtype="<u4"))

    def test_timing(self):
        path=self.root/"colors.log"
        frames={"mv0":{"frame":15,"serial":7},"mv1":{"frame":16,"serial":7},
                "z0":{"frame":15,"serial":13},"z1":{"frame":16,"serial":13}}
        rows=[f"RCVR_READ save plane=rgb sample={i} frame={15+i} serial={60+i} to=40 hr=00000000"
              for i in (0,1)]
        path.write_text("\n".join(rows))
        self.assertEqual(color_timing(path,"rgb",frames)["1"]["serial"],61)
        with self.assertRaises(ValueError):
            color_timing(path,"rgblate",frames)
        path.write_text("\n".join(rows).replace("frame=16","frame=17"))
        with self.assertRaises(ValueError):
            color_timing(path,"rgb",frames)

    def test_color_direction_background_and_object(self):
        h,w=240,320
        a=np.random.default_rng(128).normal(size=(h,w)).astype("f")
        old=np.roll(a,(-2,5),axis=(0,1))
        z=np.full_like(a,.025)
        mv=np.zeros((h,w,4),"<u2")
        clip=np.eye(4)
        clip[3,:2]=8/w,4/h
        for active in (False,True):
            if active:
                mv[...,:2]=encode(4.,-2.,"gamma",w,h)
            args=(z,mv,active,"gamma",clip,np.array([1.,0.]),np.zeros(2))
            self.assertEqual(measure(old,a,*args)["diagnostic"],"color_evidence_only")
            self.assertEqual(measure(a,old,*args)["diagnostic"],"inconclusive")
            self.assertEqual(measure(old,old,*args)["diagnostic"],"identical_colors")


if __name__=="__main__":
    unittest.main()
