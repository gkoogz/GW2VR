import unittest

from ActorDeltaTiming import analyze


def take(*parents):
    rows = []
    for i, parent in enumerate(parents):
        rows.append(dict(s=i/80, submit=i*12.5, predict=i*12.5, projected=1, requestedHz=80,
                         geometry=1, thread=1, w=2048, h=2048, failed=0, scene=1 + i//4,
                         source=i, pair=parent, fresh=int(not i or parent != parents[i-1]),
                         pairAge=40, sceneAge=90, adTick=parent, adBound=4, adGliding=3,
                         adPlayer1=1, adOther1=1, adPlayer2=0, adOther2=1,
                         adNonClip1=1, adXYZ1=1, adNonClip2=0, adXYZ2=0))
    return rows


class ActorDeltaTest(unittest.TestCase):
    def test_same_scene_new_parent_and_overlapping_evidence(self):
        rows = take(1, 2, 2, 2, 3)
        result = analyze(rows, 0, 1)
        self.assertEqual((result["pairs"], result["scenes"]), (40, 20))
        self.assertEqual((result["player1"], result["other1"], result["any1"]), (20, 20, 20))
        self.assertEqual((result["outside1"], result["outside2"]), (20, 0))
        self.assertEqual((result["ceiling1"], result["ceiling2"], result["outsideCeiling2"]), (60, 80, 60))

    def test_no_interpolation_or_held(self):
        rows = take(1, 2, 2, 2, 3)
        for r in rows:
            r.update(adPlayer1=0, adOther1=0, adOther2=0, adNonClip1=0, adXYZ1=0)
        result = analyze(rows, 0, 1)
        self.assertEqual((result["repeat1"], result["any1"], result["ceiling2"]), (20, 0, 40))
        for r in rows[1:4]:
            r.update(adTick=0, adBound=0, adGliding=0)
        result = analyze(rows, 0, 1)
        self.assertEqual((result["repeat1"], result["pairs"], result["need"]), (0, 20, 20))

    def test_incomplete_chains(self):
        rows = take(1, 1, 1, 1)
        self.assertEqual(analyze(rows, 0, 1)["any2"], 80/3)
        self.assertEqual(analyze(rows, 0, 1)["possible"], 80/3)
        self.assertEqual(analyze(rows, 1/80, 1)["any1"], 0)
        rows[1]["projected"] = 0
        self.assertEqual(analyze(rows, 0, 1)["any1"], 0)
        rows[1]["projected"] = 1
        for r in rows[1:]:
            r["predict"] += 12.5
        self.assertEqual(analyze(rows, 0, 1)["any1"], 0)

    def test_reject_stale_or_missing(self):
        rows = take(1, 1)
        rows[1]["adXYZ1"] = 0
        with self.assertRaisesRegex(ValueError, "Changed actor"):
            analyze(rows, 0, 1)
        rows[1]["adPlayer1"] = 5
        with self.assertRaisesRegex(ValueError, "Inconsistent"):
            analyze(rows, 0, 1)
        del rows[0]["adXYZ1"]
        with self.assertRaisesRegex(ValueError, "Expected actor"):
            analyze(rows, 0, 1)


if __name__ == "__main__":
    unittest.main()
