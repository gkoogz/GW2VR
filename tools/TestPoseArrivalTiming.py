import unittest
from PoseArrivalTiming import analyze


def sample(i):
    return dict(s=11 + i * .03, source=i + 1, adTime=500 + 30 * i, adSliding=1,
                adSample=460 + 30 * i, adPose=410 + 30 * i, adShadow=416 + 30 * i,
                adCredit=6, failed=0, projected=1)


class Timing(unittest.TestCase):
    def test_uses_only_new_contiguous_pairs(self):
        rows = [sample(i) for i in (0, 0, 1, 2, 4, 4)]
        a = analyze(rows)
        self.assertEqual((a["pairs"], a["steps"], a["credited"]), (4, 2, 2))
        self.assertEqual((a["regularMeanMs"], a["arrivalMeanMs"], a["arrivalFast"]), (90, 84, 0))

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
