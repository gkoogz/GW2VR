"""No disk or GPU. A full-size paired fixture at independent, known angular bounds."""
from types import SimpleNamespace
import unittest

import numpy as np

from BenchCenterProof import HEADER, SIZE, proof


class Payload:
    name = "fixture.tdp"
    def __init__(self):
        n = SIZE
        self.header = HEADER.pack(0x31504454,n,0,0,6.01,
                            1,0,0,.042,0,1,0,.025,0,0,1,.01,
                            .5,-.5,100,1,-2,2,-2,2)
        self.layers = np.full((4,n,n,4),12,np.uint8)
        core = self.layers[:,n//4:3*n//4,n//4:3*n//4,:3]
        core[1]=137
        core[2]=0
        core[3]=255
    def read_bytes(self):
        return self.header + self.layers.tobytes()
    def stat(self):
        return SimpleNamespace(st_size=len(self.header)+self.layers.nbytes)


class StereoOwnership(unittest.TestCase):
    def test_all_rays(self):
        result = proof(Payload(),strict_owner=True)[0]
        self.assertEqual(result["interior"],SIZE**2//4)
        self.assertEqual(result["exterior"],SIZE**2*3//4)
        self.assertEqual(result["edge"],0)
        self.assertEqual(result["oldInside"]+result["newOutside"],0)

    def test_thin_rim(self):
        for layer,y,x,value in [(3,160,160,254),(2,160,479,210),
                                (3,480,160,15),(1,160,159,42)]:
            with self.subTest(layer=layer,y=y,x=x):
                item=Payload()
                item.layers[layer,y,x,:3]=value
                proof(item)   # Older receipts can still be inspected.
                with self.assertRaisesRegex(ValueError,"Ownership mismatch"):
                    proof(item,strict_owner=True)

    def test_unpaired_and_invalid(self):
        payload=Payload()
        payload.header=payload.header[:-1]
        with self.assertRaisesRegex(ValueError,"Incomplete"):
            proof(payload,strict_owner=True)


if __name__=="__main__":
    unittest.main()
