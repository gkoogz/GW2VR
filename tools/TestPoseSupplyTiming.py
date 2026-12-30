import unittest
from PoseSupplyTiming import analyze


def pair(k, t, fresh=1):
    at = 1000+k*30.
    return dict(s=10+t/1000, submit=1000+t, predict=1012+t, projected=1, failed=0,
                fresh=fresh, adTick=k+1, adBegan=at, adIssued=at+10, adCompleted=at+24,
                adPose=at-56, adForward=at-43.5, adSample=at-30,
                adStream=0, adOutside=2, adActual=3, adPlayer1=5,
                adClothRaw=0, adClothHeld=0, adClothLive=1, adClothSplit=0, adClothMixed=0,
                adPlayerSplit=0, adStreamGap=0, adBeyond=0, adCompleteBase=0, adUseBase=0)


class Supply(unittest.TestCase):
    def test_room(self):
        a, b = pair(0, 27), pair(0, 39.5, 0)
        group = dict(pair(1, 55), adStreamGap=2, adBefore=1, adRelation=1, adBaseCause=9,
                     adSiblingCause=1, adBeyond=1, adBoneRow=0, adPriorRow=0, adBoneN=4, adPriorN=4)
        counts, why, joints, room = analyze([a, b, group])
        self.assertEqual(room, [6])
        self.assertEqual((counts["room5"], counts["room7"]), (1, 0))
        self.assertEqual(why["player","base","same","missing sibling","no link"], 1)
        self.assertEqual(joints["palette",0,4,0,4], 1)

    def test_exclude(self):
        a, b, c = pair(0, 26), pair(0, 38.5, 0), pair(1, 56)
        self.assertFalse(analyze([a, c])[3])
        self.assertFalse(analyze([a, dict(b,predict=b["predict"]+14), c])[3])
        self.assertEqual(analyze([a,b,dict(c,adPose=a["adPose"])])[0]["rewind"], 1)
        self.assertEqual(analyze([dict(a,adOutside=0),b,c])[0]["clipOnly"], 1)
        self.assertEqual(analyze([a,b,dict(c,adBegan=1024)])[3], [0.])

    def test_reject(self):
        a, b, c = pair(0, 26), pair(0, 38.5, 0), pair(1, 56)
        for bad in (dict(c,adTick=0),dict(c,adCompleted=0),dict(c,adForward=9999),
                    dict(c,adOutside=17),dict(c,failed=1),dict(c,adBegan=1100),dict(c,adUseBase=1)):
            with self.assertRaises(ValueError):
                analyze([a,b,bad])
        with self.assertRaises(ValueError):
            analyze([a,dict(b,adPose=943),c])


if __name__ == "__main__":
    unittest.main()
