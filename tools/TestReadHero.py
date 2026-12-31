"""Test the draw-graph reader with constructed cases or WARP fixture bytes."""
import io
import subprocess
import sys
import unittest
from pathlib import Path

from ReadHero import HEADER, RUN, SURFACE, CAP, frames, describe


def run(n, phase=5, target=1, depth=0, source=0, count=6, size=(1920,1080), sub=0):
    return RUN.pack(phase,3,target,depth,87,45,0,0,5,6,32,3 if depth else 0,0,0,
                    0,0,*size,0,0,0,0, 0,source,87,sub,*([0]*12),n,n,count,count)


def scene(*runs,flags=0,seq=1,tail=0):
    block = HEADER.pack(0x31485247,1,seq,0,flags,56,len(runs)+tail,4,len(runs),16,
                        0,0,0,1,1,1, *([0]*6))
    block += b"".join(SURFACE.pack(n,w,h,fmt,1,bind,1,1) for n,w,h,fmt,bind in
                      [(1,1920,1080,87,40),(2,456,670,87,40),
                       (3,456,670,44,72),(4,456,670,87,40)])
    return block+b"".join(runs)


def hints(*draws, **kw):
    return describe(next(frames(io.BytesIO(scene(*draws,**kw)))))["binding_candidates"]


class TestReadHero(unittest.TestCase):
    def setUp(self):
        self.model=run(1,4,2,3,count=540,size=(456,670))
        self.blit=run(2,source=2)

    def test_ordered(self):
        self.assertEqual(45_091_584,CAP)
        got=hints(self.model,run(2),run(3,source=2),run(4))
        self.assertEqual(len(got),1)
        g,=got
        self.assertEqual(g['path'],((3,0,2,1),))
        self.assertEqual((g["window_draws_before"],g["window_draws_after"]),(1,1))
        self.assertTrue(g['srv_capable'] and g["writes_depth"])
        self.assertEqual(g["depth_view"],45)

    def test_branch(self):
        got=hints(self.model,run(2,phase=4,target=4,source=2),run(3,source=4))
        self.assertEqual(got[0]['path'],((3,0,4,2),(2,0,2,1)))
        # A writer after the intermediate blit means this conservative reader
        # cannot prove an unbroken lifetime. Do not substitute the new producer.
        self.assertFalse(hints(self.model,run(2,phase=4,target=4,source=2),
                               run(3,target=2,depth=3,count=66),run(4,source=4)))

    def test_local_view(self):
        direct,=hints(run(1,depth=3,size=(456,670),count=120))
        self.assertFalse(direct["path"])
        self.assertFalse(hints(run(1,depth=3,count=120)))

    def test_false_matches(self):
        self.assertFalse(hints(self.model,run(2,phase=4,source=2)))
        self.assertFalse(hints(self.model,run(2,source=2,sub=0xffffffff)))
        self.assertFalse(hints(self.model,run(2,target=2),run(3,source=2)))
        self.assertFalse(hints(run(1,target=2,count=36),self.blit))
        self.assertFalse(hints(run(1,source=2),run(2,phase=5,target=2,depth=3,count=500)))
        for flag in (1,2,4,8,16,32,64,256):
            self.assertFalse(hints(self.model,self.blit,flags=flag))
        closed=scene(run(1,source=2),seq=2)
        trial=list(frames(io.BytesIO(scene(self.model,self.blit)+closed)))
        self.assertEqual([len(describe(f)["binding_candidates"]) for f in trial],[1,0])

    def test_refuse(self):
        wire=scene(self.model,self.blit)
        for bad in (b"",wire[:-1],wire[:201],wire[:56],wire+b'?',wire+wire,
                    scene(self.blit),scene(self.model,self.blit,tail=1),scene(run(1,target=9)),
                    scene(run(1),flags=512),b'0'*88):
            with self.assertRaises(ValueError):
                list(frames(io.BytesIO(bad)))


def verify_fixture(exe):
    text=subprocess.check_output([Path(exe).resolve(),"--warp","--wire"],text=True)
    snapshots=[bytes.fromhex(row[7:]) for row in text.splitlines() if row.startswith("sample ")]
    if len(snapshots)!=3:
        raise ValueError("Expected closed, model, closed")
    records=list(frames(io.BytesIO(b"".join(snapshots))))
    check=[describe(f)["binding_candidates"] for f in records]
    if [len(c) for c in check]!=[0,1,0]:
        raise ValueError("WARP sequence or binding mismatch")
    actual=check[1][0]
    if (actual["target"],actual["mesh_draws"],actual["depth_view"],
        actual['model_vp'],actual['consumer'])!=("448x640/f87/1x",2,45,(0,0,448,640),4):
        raise ValueError("C++ trace schema mismatch")
    print("PASS: C++ WARP bytes, 0/1/0 candidates, model and UI order verified")


if __name__=="__main__":
    if sys.argv[1:2]==["--fixture"]:
        verify_fixture(sys.argv[2])
        del sys.argv[1:3]
    unittest.main()
