import unittest
from ReferenceTiming import analyze


def snapshot():
    return dict(refMode=3, refReady=40, refEligible=30, refStarted=3, refIssued=3, refAccepted=3,
                refTested=3, refErrors=0, refFailed=0, refColors=3*64, refDepths=3*64, refNormals=0,
                refEarlyUs=1800, refLeadUs=22000, refBadColors=0, refBadDepths=0, refBadLabels=0,
                refBadNormals=0, refReused=0, failed=0, w=8, h=8)


class Proof(unittest.TestCase):
    def test_closed(self):
        row=snapshot()
        self.assertEqual(analyze([row])["done"],3)
        self.assertEqual(analyze([dict(row,refBadColors=73)])["badColors"],73)
        self.assertEqual(analyze([dict(row,refDepths=128)])["done"],2)
        self.assertEqual(analyze([dict(row,refMode=2,refReused=3,refTested=0)])["reused"],3)

    def test_invalid(self):
        row=snapshot()
        for bad in (dict(refTested=0),dict(refBadColors=0.5),dict(refDepths=96),dict(refColors=128),
                    dict(refErrors=1),dict(refFailed=1),dict(refMode=2),dict(refMode=0),dict(failed=1),
                    dict(w=0),dict(refIssued=4),dict(refTested=4),dict(refReused=3),dict(refNormals=4096)):
            with self.assertRaises(ValueError,msg=bad):
                analyze([dict(row,**bad)])
        for bad in (dict(refEligible=31),dict(w=10),dict(refMode=4),dict(failed=1)):
            with self.assertRaises(ValueError,msg=bad):
                analyze([dict(row,**bad),row])
