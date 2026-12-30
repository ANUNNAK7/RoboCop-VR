"""Synthetic pitched D3D12 readbacks. No graphics API or engine access."""
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

import raw_motion as r

WORK = Path(__file__).resolve().parents[3] / ".qa/native39/analysis"
SIZE = 205, 90
RECTS = 2, 4, 97, 81, 105, 4, 97, 81
MP, ZP = 1792, 1024


def encode(dx, dy, codec, width=97, height=81):
    current_minus_prev = np.array([-dx * 2/width, dy * 2/height])
    if codec == "gamma":
        current_minus_prev = np.sign(current_minus_prev) * np.sqrt(2*np.abs(current_minus_prev))
    return np.rint(32767 + current_minus_prev*(65535*0.2495)).astype("<u2")


def fixture(root, codec="linear", right=(8,-3), wide=False):
    w, h = SIZE
    step = 8 if wide else 4
    zp = MP if wide else ZP
    velocity = bytearray([255]) * (MP*h)
    depth = bytearray([255]) * (zp*h)
    v = np.ndarray((h,w,4), "<u2", buffer=velocity, strides=(MP,8,2))
    z = np.ndarray((h,w), "<f4", buffer=depth, strides=(zp,step))
    # Poison every unobserved pixel and padding. No eye shares storage.
    for i, x in enumerate((2,105)):
        rg = v[4:85,x:x+97]
        eye = z[4:85,x:x+97]
        eye[:]=0.5
        eye[:9]=0.
        rg[:]=0
        rg[12:22,...,:2]=32767
        rg[30:67,30:69,:2]=encode(*(right if i else (8,-3)),codec)
        rg[30:67,30:69,2:]=[32768,77]
    m, d = root/"velocity.raw", root/"depth.raw"
    m.write_bytes(velocity)
    d.write_bytes(depth)
    return m, d


def sidecars(m,d):
    for path, pitch, step, channels, dtype, gpu, view, copy in (
            (m,MP,8,4,"<u2",9,11,9),(d,ZP,4,1,"<f4",19,20,39)):
        meta = dict(width=SIZE[0],height=SIZE[1],pitch=pitch,rowBytes=SIZE[0]*step,
                    pixelBytes=step,channels=channels,dtype=dtype,resourceFormat=gpu,
                    viewFormat=view,copyFormat=copy,plane=0,subresource=0,sourceState=4)
        path.with_suffix(".json").write_text(json.dumps(meta),encoding="utf-8")


class ReadbackTests(unittest.TestCase):
    def setUp(self):
        WORK.mkdir(parents=True,exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)

    def test_game_profiles(self):
        for game,w,h,ew,eh,rx in (("rc",2824,1588,1409,1585,1412),("rc",1288,724,641,721,644),
                                   ("ub",4224,2376,2112,2376,2112),("ub",1536,864,768,864,768)):
            self.assertEqual(r.geometry(game,(w,h),None), ((0,0,ew,eh),(rx,0,ew,eh)))
        for bad in ((0,0,97,81,96,0,97,81),(0,0,97,81,105,0,96,81),
                    (2,4,97,81,109,4,97,81),(0,-1,97,81,105,-1,97,81)):
            with self.assertRaises(ValueError):
                r.geometry("rc",SIZE,bad)
        with self.assertRaises(ValueError):
            r.geometry("rc",(1536,864),None)

    def test_pitched_plane0_both_encodings(self):
        for codec in r.CODECS:
            m,d = fixture(self.root,codec)
            sidecars(m,d)
            preview = self.root/"preview.png"
            data = r.analyze("rc",m,d,rects=RECTS,preview_path=preview)
            self.assertFalse(data["verified"])
            self.assertIsNone(data["selectedCodec"])
            self.assertTrue(data["identicalDepth"] and data["identicalRG"])
            self.assertEqual(data["comparison"][codec]["diagnostic"],"similar_aggregate_only")
            self.assertEqual(data["depth"]["pixelBytes"],4)
            self.assertTrue(json.dumps(data, allow_nan=False))
            with Image.open(preview) as image:
                self.assertEqual(image.format,"PNG")
                self.assertGreater(len(image.getcolors(maxcolors=65536)),6)
            for eye in data["eyes"]:
                self.assertEqual(eye["state"],"motion_candidates")
                self.assertEqual(eye["counts"]["neutralRG"],970)
                self.assertEqual(eye["counts"]["depthZero"],9*97)
                self.assertEqual(eye["counts"]["zeroRGWithSurfaceDepth"],(81-9-10)*97-37*39)
                self.assertEqual(eye["counts"]["nonNeutralWithSurfaceDepth"],37*39)
                self.assertEqual(eye["counts"]["maxComponent"],0)
                self.assertEqual(eye["counts"]["depthInvalid"],0)
                stats=eye["hypotheses"][codec]
                np.testing.assert_allclose(stats["medianMovingVector"], [8,-3], atol=.002)
                self.assertEqual(stats["movingSamples"],37*39)
                self.assertFalse(stats["outOfEyeSamples"])

    def test_direction_and_scale(self):
        for right,expected in (((-8,3),"directions_differ"),((16,-6),"scales_differ"),((0,0),"too_few_moving_samples")):
            m,d = fixture(self.root,right=right)
            data=r.analyze("ub",m,d,size=SIZE,rects=RECTS,motion_pitch=MP,depth_pitch=ZP)
            self.assertEqual(data["comparison"]["linear"]["diagnostic"],expected)
            self.assertFalse(data["identicalRG"] or data["verified"])

    def test_empty_stationary_or_bad(self):
        v=np.zeros((16,16,4),"<u2")
        z=np.zeros((16,16),"<f4")
        def inspect():
            return r.inspect_eye(v,z,(0,0,16,16))
        self.assertEqual(inspect()["state"],"clear_rg_and_depth")
        z[:]=.6
        self.assertEqual(inspect()["state"],"surfaces_without_written_motion")
        self.assertEqual(inspect()["hypotheses"]["linear"]["sampleCount"],0)
        v[:,:,:2]=32767
        self.assertEqual(inspect()["state"],"neutral_codes_only_on_surfaces")
        self.assertEqual(inspect()["hypotheses"]["gamma"]["speedIncludingNeutral"]["max"],0)
        v[:,:,:2]=32768
        self.assertEqual(inspect()["state"],"uniform_non_neutral_codes")
        v[:,:,0]=0
        self.assertEqual(inspect()["counts"]["oneZeroComponent"],256)
        self.assertEqual(inspect()["state"],"no_decodable_surface_motion")
        z[0,:3]=[np.nan,-.1,1.1]
        self.assertEqual(inspect()["counts"]["depthInvalid"],3)
        self.assertEqual(inspect()["state"],"invalid_depth")
        self.assertTrue(json.dumps(inspect(),allow_nan=False))

    def test_bad_metadata_or_length(self):
        m,d=fixture(self.root)
        sidecars(m,d)
        with self.assertRaises(ValueError):
            r.analyze("ub",m,d,rects=RECTS,motion_pitch=MP+256)
        with self.assertRaises(ValueError):
            r.analyze("ub",m,d,rects=RECTS,size=(SIZE[0],SIZE[1]-1))
        meta=d.with_suffix(".json")
        original=json.loads(meta.read_text())
        for field,value in (("plane",1),("dtype","<u4"),("pixelBytes",8),("viewFormat",11),("pitch",32)):
            meta.write_text(json.dumps({**original,field:value}))
            with self.assertRaises(ValueError):
                r.analyze("ub",m,d,rects=RECTS)
        meta.write_text(json.dumps(original))
        m.write_bytes(m.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            r.analyze("ub",m,d,rects=RECTS)

    def test_explicit_depth_stride_and_final_row(self):
        m,d=fixture(self.root,wide=True)
        d.write_bytes(d.read_bytes()[:(SIZE[1]-1)*MP+SIZE[0]*8])
        data=r.analyze("rc",m,d,size=SIZE,rects=RECTS,motion_pitch=MP,depth_pitch=MP,depth_pixel_bytes=8)
        self.assertEqual(data["eyes"][1]["counts"]["depthInvalid"],0)
        self.assertEqual(data["eyes"][1]["positiveDepth"]["p50"],.5)
        d.write_bytes(d.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            r.analyze("rc",m,d,size=SIZE,rects=RECTS,motion_pitch=MP,depth_pitch=MP,depth_pixel_bytes=8)


if __name__=="__main__":
    unittest.main()
