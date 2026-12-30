"""Parallel stereo on an analytic sloped plane, and negative controls."""
import unittest
import numpy as np

from raw_disparity import measure


def scene(near=2.3):
    fx,baseline=180.,6.4
    y,x=np.indices((288,384),dtype=float)
    a=.025+1.e-5*y
    b=2.e-5+2.e-7*y
    # zL(x)=a+bx, xR=x-k*zL(x), so zR(u)=(a+bu)/(1-k*b).
    left=(a+b*x).astype("<f4")
    right=((a+b*x)/(1-fx*baseline/near*b)).astype("<f4")
    return left,right,np.ones_like(left,dtype=bool),fx,baseline


class DisparityTests(unittest.TestCase):
    def test_scale_and_both_directions(self):
        for near in (.85,2.3,10.):
            a,b,mask,fx,base=scene(near)
            for z,other,direction in ((a,b,-1),(b,a,1)):
                result=measure(z,other,mask,direction,fx,base)
                self.assertAlmostEqual(result["nearCmIfAssumed"],near,delta=.001)
                self.assertGreater(result["fit"]["fractionUnderQuarterPx"],.7)
                self.assertLess(result["fit"]["medianPx"],.005)
                # A wrong assumed baseline scales the inferred near too.
                doubled=measure(z,other,mask,direction,fx,2*base)
                self.assertAlmostEqual(doubled["nearCmIfAssumed"],2*near,delta=.002)

    def test_rejects_bad_geometry(self):
        a,b,mask,fx,base=scene()
        for z,other,m,d in ((a,a,mask,-1),(a,b,mask,1),(a,b,~mask,-1),
                            (np.zeros_like(a),b,mask,-1),(a,np.zeros_like(b),mask,-1)):
            self.assertIsNone(measure(z,other,m,d,fx,base)["nearCmIfAssumed"])
        b[4,6]=float("nan")
        self.assertEqual(measure(a,b,mask,-1,fx,base)["diagnostic"],"invalid_depth")
        with self.assertRaises(ValueError):
            measure(a,b,mask,-1,0.,base)


if __name__=="__main__":
    unittest.main()
