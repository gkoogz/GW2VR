import unittest
from PoseArrivalTiming import analyze, observed


def sample(i):
    return dict(s=11 + i * .03, source=i + 1, adTick=5 + 2*i, predict=540 + 30*i,
                adTime=500 + 30 * i, adSliding=1,
                adSample=460 + 30 * i, adPose=410 + 30 * i, adShadow=416 + 30 * i,
                adCredit=6, failed=0, projected=1)


class Timing(unittest.TestCase):
    def test_observed_keeps_scene_changes_gaps_and_backwards_motion(self):
        rows = [dict(sample(i), scene=1+(i>=2), adPublication=480+30*i) for i in (0,0,1,2,5)]
        rows[3].update(adSample=481, adPose=439, adPublication=560.015)
        r = observed(rows)
        self.assertEqual((r["seenPairs"], r["seenSteps"], r["sampleReverse"],
                          r["poseReverse"], r["poseRace"]), (4,3,1,1,1))
        self.assertAlmostEqual(r["raceMax"], .015)
        self.assertEqual(r["stepMax"], 31)
        self.assertAlmostEqual(r["stepRms"], (2*31*31/3)**.5)
        rows[3].update(adTime=0, adPose=0, adSample=0)
        r = observed(rows)
        self.assertEqual((r["missing"], r["seenSteps"], r["stepRms"]), (1,1,0))
        rows[1]["adPose"] += 1
        with self.assertRaisesRegex(ValueError, "held stereo"):
            observed(rows)

    def test_uses_only_new_contiguous_pairs(self):
        rows = [sample(i) for i in (0, 0, 1, 2, 5, 5)]
        a = analyze(rows)
        self.assertEqual((a["pairs"], a["steps"], a["credited"]), (4, 2, 2))
        self.assertEqual((a["regularMeanMs"], a["arrivalMeanMs"], a["arrivalFast"]), (90, 84, 0))

    def test_display_changes_independently_of_posts(self):
        rows = [sample(i) for i in (0, 0, 1, 2, 3, 4)]
        for r, src in zip(rows, (1, 2, 2, 2, 2, 3)):
            r["source"] = src
        rows[4].update(adSliding=0, adPose=rows[4]["adSample"])
        a = analyze(rows)
        self.assertEqual((a["pairs"], a["steps"], a["allSteps"], a["interruptions"]), (5, 2, 4, 1))
        self.assertEqual((a["allBackwards"], a["regularDisplayRms"]), (1, 0))
        self.assertGreater(a["allDisplayRms"], 0)
        rows[1]["adTime"] += 1
        with self.assertRaises(ValueError):
            analyze(rows)

    def test_frozen(self):
        rows = [sample(i) for i in range(3)]
        rows[1]["adPose"] = rows[0]["adPose"]
        r = analyze(rows)
        self.assertEqual((r["regularStill"], r["regularFast"], r["arrivalStill"]), (1, 1, 0))

    def test_refuse(self):
        for key, bad in [("adShadow", 800), ("failed", 1), ("adSliding", 0), ("projected", 0)]:
            rows = [sample(i) for i in range(4)]
            rows[1][key] = bad
            with self.assertRaises(ValueError):
                analyze(rows)


if __name__ == "__main__":
    unittest.main()
