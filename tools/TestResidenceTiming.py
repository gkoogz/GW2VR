import unittest

from ResidenceTiming import changes, study, occupancy
from TestSceneTiming import sample
from CompareSceneTiming import match


class ResidenceTest(unittest.TestCase):
    def test_logical_size_matters(self):
        small = ("same", [dict(draws=800, tileMiB=40)])
        large = ("same", [dict(draws=800, tileMiB=85)])
        self.assertTrue(match(small, [large]))
        self.assertFalse(match(small, [large], tile_tolerance=.15))
        self.assertTrue(match(large, [small, large], tile_tolerance=.15))
        with self.assertRaises(ValueError):
            match(small, [("same", [dict(draws=800)])], tile_tolerance=.15)

    def test_lane_cost_excludes_incomplete_and_nested_samples(self):
        good = dict(draw=11, fence=7, decode=7, queue=12, upload=4, pickup=3, adopt=17)
        costs = occupancy([good, dict(good, queue=5), dict(good, upload=0)], 50)
        self.assertEqual((costs["observed"], costs["occupied"], costs["over"]), (2, 37.5, 1))
        self.assertEqual(costs["queueRescue"], 1)
        self.assertFalse(occupancy([{}]))

    def test_absent_and_reset(self):
        with self.assertRaises(ValueError):
            changes([sample(1)])
        with self.assertRaises(ValueError):
            changes([{"compared": 91}, {"compared": 0}, {"compared": 110}])

    def test_only_deltas_in_window(self):
        data = [dict(sample(i), adjacent=i % 2, compared=78+i//4, cachedBytes=(34+i//4)<<20,
                     checkedBytes=(34+i//4)<<21, skippedBC=333+i//4*3) for i in range(270)]
        sample_result = study(data, 1, 3)
        self.assertEqual(sample_result["adjacentPct"], 50)
        self.assertEqual(sample_result["savedPerScene"], 1)
        self.assertEqual(sample_result["checkedPerScene"], 2)
        self.assertEqual(sample_result["copiesPerScene"], 3)
        self.assertNotIn("streamHits", sample_result)


if __name__ == "__main__":
    unittest.main()
