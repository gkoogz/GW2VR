"""Validate GPU replay receipts with synthetic inputs, without game files or a GPU."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from BenchReplay import compare, fixtures, input_key, parse_result, FIXTURE_FILES


class EyeChecks(unittest.TestCase):
    def test_replay_shape_and_attachment_identity(self):
        with TemporaryDirectory() as d:
            root=Path(d).resolve()
            folder=root/"tapes"
            folder.mkdir()
            v=dict(id="pass-one",path="tapes",kind="incident",poses=[7])
            self.assertEqual(fixtures(root,[v],None,None),[("pass-one",folder,"incident",[7])])
            for condition in (dict(path="../outside"),dict(path="frame-audit"),
                              dict(poses=[7,7]),dict(kind="other"),dict(poses=[-1])):
                with self.assertRaises(ValueError):
                    fixtures(root,[dict(v,**condition)],None,None)
            with self.assertRaises(ValueError):
                fixtures(root,[v],None,1821)
            for filename in ["eyes.tsv","camera.tsv"]+["07-0-"+f for f in FIXTURE_FILES["incident"]]:
                (folder/filename).write_text(filename)
            first=input_key(folder,"incident",7)
            (folder/"07-0-lights.bin").write_text("lamps")
            self.assertNotEqual(input_key(folder,"incident",7),first)
            (folder/"07-0-clean.ppm").unlink()
            with self.assertRaises(OSError):
                input_key(folder,"incident",7)

    def test_complete_and_ordered(self):
        out=("pose,width,height,repeat,reference_gpu_ms,eye_gpu_ms,second_eye_gpu_ms\n"
             "3,720,720,0,.125,1,1.1\n3,720,720,1,.125,1.2,1.1\n")
        err=("adapter 1234:abcd memory 4000 level c100\n"
             "first pose 3 color 0000000000000000 depth 0123456789abcdef\n"
             "hash pose 3 color 0000000000000001 depth 0123456789abcdef\n")
        _,samples=parse_result(out,err,"lighting",[3],2,720)
        self.assertNotEqual(samples[0]["firstColor"],samples[0]["color"])
        self.assertEqual(samples[0]["ms"],2.325)
        for badout,baderr in ((out,err+err),(out,err.replace("pose 3","pose 0")),
                              (out,err.replace("first pose","bad pose")),
                              (out,err.replace("0123456789abcdef","none",1)),
                              (out,err.replace("adapter","unknown")),(out.replace(".125","inf"),err),
                              (out.replace("1.2","-1"),err),(out.replace("720","719"),err),
                              (out.replace(",1,.125",",0,.125"),err)):
            with self.assertRaises(ValueError):
                parse_result(badout,baderr,"lighting",[3],2,720)

    def test_compare_only_same_input(self):
        image=dict(key="check",kind="lighting",pose=3,inputSha256="input",size=(720,720),color="0",depth="1",
                   firstColor="2",firstDepth="3",ms=4.)
        a=dict(model="test",adapter="gpu",system="driver",samples=12,resample=None,results=[image])
        self.assertFalse(compare(a,a)[0]["changed"])
        self.assertEqual(compare(a,dict(a,results=[dict(image,depth="changed")]))[0]["changed"],["depth"])
        self.assertEqual(compare(a,dict(a,results=[dict(image,firstColor="changed")]))[0]["changed"],["firstColor"])
        for b in (dict(a,adapter="other"),dict(a,system="other"),dict(a,results=[dict(image,inputSha256="other")])):
            with self.assertRaises(ValueError):
                compare(a,b)


if __name__=="__main__":
    unittest.main()
