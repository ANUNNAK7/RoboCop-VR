"""Independent analytic plane fixtures for sparse motion reprojection."""
import unittest
import numpy as np

import raw_background as bg


def fixture():
    h,w=448,576
    fx,fy=bg.lens("rc",w,h)
    y,x=np.indices((h,w),dtype=float)
    u,v=x+.5-w/2,y+.5-h/2
    # Patchwork with varying depth, orientation and slanted planar patches.
    i,j=x//96,y//112
    sx=(2*(i%2)-1)*(.18+.21*j/max(1,j.max()))
    sy=(2*(j%2)-1)*(.2+.13*i/max(1,i.max()))
    a=.004+.003*((i+3*j)%7)
    b,d=a*sx/fx,a*sy/fy
    z0=a+b*u+d*v
    # Rotate about camera Y in image space, translate in units of near.
    angle=np.deg2rad(-.178)
    tx,ty,tz=-.179,-.022,.03
    dx,dy=.625,5/9
    qx=np.cos(angle)*u/fx+np.sin(angle)
    qy=v/fy
    qz=np.cos(angle)-np.sin(angle)*u/fx
    c=a+b*dx+d*dy
    z1=(c*qz+b*fx*qx+d*fy*qy)/(1-c*tz-b*fx*tx-d*fy*ty)
    return (np.zeros((h,w,4),"<u2"),z0.astype("<f4"),z1.astype("<f4"),
            fx,fy,.85,(dx,dy),(0.,0.))


class BackgroundTests(unittest.TestCase):
    def test_motion_inverse_and_convention(self):
        args=fixture()
        out=bg.measure(*args)
        self.assertEqual(out["diagnostic"],"replay_fit_only")
        np.testing.assert_allclose(out["rotationImageDegrees"],[0.,-.178,0.],atol=.002)
        np.testing.assert_allclose(out["translationImageCmIfAssumed"],np.array([-.179,-.022,.03])*.85,atol=.002)
        self.assertLess(out["heldOut"]["medianPx"],.005)
        self.assertGreater(out["heldOut"]["fractionUnderQuarterPx"],.93)
        a,b=[np.array(out[k]) for k in ("clipToPrevious","previousToClip")]
        np.testing.assert_allclose(a@b,np.eye(4),atol=2.e-6)
        np.testing.assert_allclose(b@a,np.eye(4),atol=2.e-6)
        # Camera-space Y points up. Negative image-space ty raises NDC.y.
        self.assertGreater(a[2,1],0.)
        # Directions at infinity are translated by rotation only.
        direction=np.array([0.,0.,0.,1.])@a
        self.assertAlmostEqual(direction[0]/direction[3],np.tan(np.deg2rad(-.178))*2*args[3]/576,places=5)

    def test_motion_rejects_bad_frames(self):
        mv,z0,z1,*rest=fixture()
        for z in (z0,np.zeros_like(z1),np.ones_like(z1)):
            self.assertNotIn("clipToPrevious",bg.measure(mv,z0,z,*rest))
        mv[...,0]=1
        self.assertNotIn("clipToPrevious",bg.measure(mv,z0,z1,*rest))
        z0[2,2]=np.nan
        self.assertEqual(bg.measure(mv,z0,z1,*rest)["diagnostic"],"invalid_depth")


if __name__=="__main__":
    unittest.main()
