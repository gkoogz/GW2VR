import unittest

from BodyTiming import analyze
from TestPoseBreakTiming import record


def point(i, smooth):
    return dict(record(i, smooth), adSample=100+22*i, adPublication=113+22*i, scene=i//2+1)


class BodyTests(unittest.TestCase):
    def test_actor_stop_not_lost_at_change_of_second(self):
        rows = [point(i, y) for i, y in enumerate((1, 1, 0, 0, 1))]
        for i, row in enumerate(rows):
            row["s"] = 10.95+i*.025
        result = analyze(rows[:2]+[dict(rows[1], predict=191)]+rows[2:])
        self.assertEqual(result["pairs"], 5)
        for k in ("stop", "start", "glide", "none"):
            self.assertEqual(result[k+"Count"], 1)
        self.assertAlmostEqual(sum(result[k+"Loss"] for k in ("stop", "start", "glide", "none")), 100)
        self.assertEqual((result["stopRms"], result["startRms"], result["over20"]), (34, 40, 2))
        self.assertEqual((result["movingPct"], result["poseReverse"]), (60, 1))
        self.assertNotIn("sourceJoined", result)

    def test_uses_submitted_slots_and_keeps_missing_distinct(self):
        r = [point(0, 1), dict(point(1, 1), adJoined=0), point(2, 1)]
        result = analyze(r)
        self.assertAlmostEqual(result["movingPct"], 200/3)
        self.assertEqual(result["stopCount"], 1)
        r[1]["adPose"] = 0
        with self.assertRaises(ValueError):
            analyze(r)

    def test_consecutive_turns(self):
        r = [point(i, 1) for i in range(5)]
        result = analyze(r)
        self.assertEqual(result["glideRms"], 3)
        self.assertEqual(result["glideLoss"], 100)
        self.assertIsNone(result["stopRms"])


if __name__ == "__main__":
    unittest.main()
