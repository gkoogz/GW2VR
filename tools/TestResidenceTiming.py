import unittest

from ResidenceTiming import changes, study, occupancy
from TestSceneTiming import sample
from CompareSceneTiming import match


class ResidenceTest(unittest.TestCase):
    def test_adjacent_capture_is_an_independent_control(self):
        def visit(pct):
            return ("same", [dict(draws=820, adjacentPct=pct)])
        self.assertFalse(match(visit(100), [visit(92)], adjacent_points=5))
        self.assertEqual(match(visit(100), [visit(95), visit(0)], adjacent_points=5)[0][0]["draws"], 820)
        for invalid in (-1, 102):
            with self.assertRaises(ValueError):
                match(visit(0), [visit(100)], adjacent_points=invalid)
        with self.assertRaises(ValueError):
            match(("same", [dict(draws=800)]), [visit(10)], adjacent_points=10)

    def test_pose_coverage_is_in_percentage_points(self):
        def visit(pct):
            return ("same", [dict(draws=800, poseCoverage=pct)])
        self.assertFalse(match(visit(50), [visit(39)], pose_points=10))
        ref, _ = match(visit(50), [visit(40), visit(61)], pose_points=10)[0]
        self.assertEqual(ref["poseCoverage"], 40)
        with self.assertRaises(ValueError):
            match(visit(0), [visit(None)], pose_points=10)
        with self.assertRaises(ValueError):
            match(visit(0), [visit(1)], pose_points=-1)
        with self.assertRaises(ValueError):
            match(visit(0), [visit(101)], pose_points=1)

    def test_pair_and_world_delays_stay_separate(self):
        trial = ("same", [dict(draws=900, tileMiB=41)])
        control = [("same", [dict(draws=920, tileMiB=42, queue=7, gap95=80, pairGap95=36)]),
                   ("same", [dict(draws=910, tileMiB=40, queue=5, gap95=60, pairGap95=44)])]
        ref, _ = match(trial, control, tile_tolerance=.15)[0]
        self.assertEqual((ref["queue"], ref["tileMiB"], ref["gap95"], ref["pairGap95"]), (6, 41, 70, 40))
        self.assertIsNone(ref["poseCoverage"])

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

    def test_source_revisions(self):
        data = [dict(sample(i), adjacent=0, compared=i//4*10, cachedBytes=0, checkedBytes=0,
                     skippedBC=0, texArms=3, texPeak=34<<20, texPredicted=i//4*8,
                     texWrong=0, texMatchBytes=(i//4)<<22) for i in range(270)]
        result = study(data, 1, 3)
        self.assertEqual((result["texHitPct"], result["texMiB"], result["texPeakMiB"],
                          result["texArmed"]), (80, 4, 34, 3))
        for i, row in enumerate(data):
            row["texWrong"] = i*4
        with self.assertRaises(ValueError):
            study(data, 1, 3)

    def test_receipts(self):
        data = [dict(sample(i), adjacent=0, compared=0, cachedBytes=0, checkedBytes=0,
                     skippedBC=0, txSent=i//4, txRefs=i//4*5, txImported=i//4*3,
                     txBytes=(i//4)<<20, txReused=(i//4)*19<<20) for i in range(270)]
        result = study(data, 1, 3)
        self.assertEqual((result["txSentMiB"], result["txSavedMiB"], result["txAvoidPct"],
                          result["txRefsPerScene"], result["txImportsPerScene"]), (1, 19, 95, 5, 3))

    def test_work_intervals(self):
        from UpdateTiming import analyze, builder, capture
        data = [dict(sample(i), scanCount=i//2, makeCount=i//3, eyePasses=i*2,
                     eyeDraws=i*8, uniformBytes=i//3*2048, uniformRanges=i//3,
                     issueUs=i*200, **{k: i//2*1500 for k in capture.split()},
                     **{k: i//3*300 for k in builder.split()}) for i in range(270)]
        result = analyze(data, 1, 3)
        self.assertEqual((result["stageMs"], result["packMs"], result["issueMs"],
                          result["uniformKiB"], result["drawsPerPass"]), (1.5, .3, .1, 2, 4))
        data[133]["makeCount"] = 0
        with self.assertRaises(ValueError):
            analyze(data, 1, 3)


if __name__ == "__main__":
    unittest.main()
