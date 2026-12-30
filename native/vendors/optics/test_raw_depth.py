"""CPU fixtures for packed depth and the independent motion mask diagnostic."""
import json
import unittest
import numpy as np

import raw_coverage as coverage
import raw_depth as depth
from test_raw_motion import encode


def scene(codec="gamma",scale=1,shift=(.625,-.375)):
    h,w=256,352
    y,x=np.indices((h,w),dtype=float)
    def surface(u,v):
        # Non-flat surface with varied local normals, independent of RG.
        return .08+2.e-5*u+6.e-5*v+3.e-7*u*v
    mv=np.zeros((h,w,4),"<u2")
    dx=np.where((x//48)%2==0,-8.,12.)
    dy=np.where((y//64)%2==0,6.,-10.)
    for ux in (-8.,12.):
        for uy in (6.,-10.):
            where=(dx==ux)&(dy==uy)
            mv[where,:2]=encode(ux,uy,codec,w,h)
    dz=np.where((x//48)%2==0,.0001,-.00015).astype("<f4")
    bits=dz.view("<u4")
    mv[...,2]=(bits>>16).astype("<u2")
    mv[...,3]=((bits&0xFFFC)|3).astype("<u2")
    z0=surface(x,y).astype("<f4")
    z1=surface(x+dx*scale+shift[0],y+dy*scale+shift[1]).astype("<f4")+dz
    return mv,z0,z1


class DepthTests(unittest.TestCase):
    def test_correct_decode(self):
        for codec in ("linear","gamma"):
            for k in (1,-1,.5,2):
                result=depth.report_eye(*scene(codec,k))
                self.assertEqual(result["candidate"],f"{codec}:{k:+g}")
                measured=result["scores"][result["candidate"]]["fitOffset"]
                np.testing.assert_allclose(measured,[.625,-.375],atol=.04)
                self.assertTrue(json.dumps(result,allow_nan=False))

    def test_constant_depth_and_bad_delta(self):
        mv,z0,z1=scene()
        self.assertIsNone(depth.report_eye(mv,z0,z0)["candidate"])
        self.assertIsNone(depth.report_eye(mv,z0,np.ones_like(z1))["candidate"])
        mv[...,2:]=0
        self.assertIsNone(depth.report_eye(mv,z0,z1)["candidate"])
        mv[...,2:]=65535
        result=depth.report_eye(mv,z0,z1)
        self.assertIsNone(result["candidate"])
        self.assertEqual(result["diagnostic"],"inconsistent_packed_depth")
        z1[2,3]=float("nan")
        self.assertEqual(depth.report_eye(mv,z0,z1)["diagnostic"],"invalid_depth")

    def test_only_mask(self):
        h,w=240,336
        current=np.zeros((h,w,4),"<u2")
        current[48:190,85:235,:2]=encode(10,6,"gamma",w,h)
        prev=np.roll(current,(6,10),axis=(0,1))
        report=coverage.report_eye(prev,current)
        self.assertEqual(report["candidate"],"gamma:+1")
        self.assertIsNone(coverage.report_eye(current,current)["candidate"])
        self.assertIsNone(coverage.report_eye(prev,np.zeros_like(prev))["candidate"])


if __name__=="__main__":
    unittest.main()
