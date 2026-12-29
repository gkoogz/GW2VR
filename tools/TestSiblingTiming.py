import unittest

from SiblingTiming import analyze, fields, summarize


def row(pair=2, side=0, forced=0):
    d = dict.fromkeys(fields, 0)
    d.update(pair=pair, scene=4, side=side, width=100, height=100, repeat=1, natural=1-forced,
             forced=forced, selected=1, result=2, clock=pair*20, capture=18, pose=12,
             parentPose=11, samePath=1, sameParams=1, sameMask=1, native=1, material=1,
             commitPx=2500, shadePx=4000, stripPx=5000)
    return d


class SiblingTimingTests(unittest.TestCase):
    def test_out_of_order(self):
        rows = [row(2, 1), row(3, 0, 1), row(2, 0), row(3, 1, 1), row(4, 0)]
        rows[3].update(sameMask=0, lit=10, outsideLit=3)
        pairs, status, samples = analyze(rows)
        self.assertEqual((pairs["repeat"], pairs["natural"], pairs["incomplete"]), (2, 1, 1))
        self.assertEqual(status["compared"], 5)
        self.assertTrue(samples[0]["same"])
        self.assertFalse(samples[1]["same"])
        stats = summarize(samples)
        self.assertEqual((stats["commitPxPct50"], stats["stripPxPct95"]), (25, 50))
        self.assertEqual((stats["outsideLit"], stats["maxOutsideLit"]), (1, 3))

    def test_ineligible(self):
        pairs, status, samples = analyze([row(), dict(row(2, 1), result=4, natural=0)])
        self.assertEqual((pairs["repeat"], pairs["natural"], status["camera"]), (1, 0, 1))
        self.assertEqual(samples, [])

    def test_post(self):
        rows = [dict(row(2, i), postTiles=1, postPx=256, postRingTiles=4,
                     postRingPx=1024, lit=7, postOutsideLit=i) for i in range(2)]
        stats = summarize(analyze(rows)[2])
        self.assertEqual((stats["postPxPct50"], stats["postRingPxPct95"]), (2.56, 10.24))
        self.assertEqual(stats["postOutsideLit"], 1)
        with self.assertRaisesRegex(ValueError, "post-recovery"):
            analyze([dict(rows[0], postPx=1025)])

    def test_invalid(self):
        for other in (row(), dict(row(2, 1), scene=9), dict(row(2, 1), stripPx=3000),
                      dict(row(2, 1), outsideZ=5), dict(row(2, 1), forced=1)):
            with self.assertRaises(ValueError):
                analyze([row(), other])


if __name__ == "__main__":
    unittest.main()
