import unittest
from RecoveryTiming import compare
from TestSceneTiming import sample


def run():
    for i in range(2700):
        r = sample(i)
        t = r["s"]
        r["ease"] = 0 if t < 6 or t >= 12 else 2 if 8 <= t < 10 else 1
        r["wait"] = 103 if i in (428, 608) else 8
        yield r


class TestRecovery(unittest.TestCase):
    def test_both_hitches(self):
        v = compare(list(run()))
        self.assertAlmostEqual(v["seconds"], 12-608/90)
        self.assertEqual(v["gaps"], 0)
        self.assertAlmostEqual(v["pairs"], 30, delta=.15)

    def test_exclude_contaminated(self):
        rows = list(run())
        rows[610]["wait"] = 101
        with self.assertRaisesRegex(ValueError, "ambiguous"):
            compare(rows)
        rows[610]["wait"] = 10
        rows[-1]["ease"] = 1
        with self.assertRaisesRegex(ValueError, "Unfinished"):
            compare(rows)
