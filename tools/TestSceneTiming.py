import unittest

from SceneTiming import group, measure
from CompareSceneTiming import match, windows


def sample(index):
    return dict(s=index / 90, submit=1000 * index / 90, projected=1, geometry=1,
                thread=1, w=1821, h=1821, source=index//2+1, pair=index//3+1,
                scene=index//4+1, pose=100+index//3, sceneAge=50+index%4*10,
                pairAge=20, fresh=int(index%3 == 0), failed=0, requestedHz=90,
                eligible=10, reused=9, calls=150, creates=4, saved=1024*1024,
                build=5 if index%4 == 0 else 0, waiting=2, blocks=1)


class SceneTimingTest(unittest.TestCase):
    def test_first_display_and_discontinuities(self):
        data = [dict(sample(i), sceneAge=20+10*(i % 4)) for i in range(180)]
        result = measure(data, 0, 3)
        self.assertEqual((result["firstAge50"], result["firstAge95"], result["age50"]), (20, 20, 35))
        self.assertEqual((result["sourceBreaks"], result["sceneBreaks"]), (0, 0))
        for row in data[20:]:
            row["source"] += 1
            row["scene"] -= 3
        jumped = measure(data, 0, 3)
        self.assertEqual((jumped["sourceBreaks"], jumped["sceneBreaks"]), (1, 1))
        self.assertEqual(group([result, jumped])["sourceBreaks"], 1)

    def test_separate_clocks(self):
        data = [sample(i) for i in range(181)]
        result = measure(data, 0, 3)
        self.assertEqual((result["Hz"],result["game"],result["pairs"]), (90,45,30))
        self.assertEqual(result["scenes"], 22.5)
        self.assertEqual(result["poseAdvances"], 30)
        self.assertEqual(result["reversals"], 0)
        self.assertAlmostEqual(result["gap95"], 4000/90)
        self.assertAlmostEqual(result["pairGap95"], 3000/90)
        self.assertEqual((result["pairAge50"], result["pairAge95"]), (20, 20))
        self.assertEqual(result["build"], 5)
        self.assertEqual(result["meshHit"], 90)
        self.assertNotIn("tiles",result)

    def test_no_actor_and_extra_tile_counters(self):
        data = [dict(sample(i), pose=0, tiles=7, recycled=6, failedTiles=0,
                     tileBytes=2<<20) for i in range(181)]
        data[8]["reused"]=0
        data[23]["failedTiles"]=1
        result = measure(data, 0, 3)
        self.assertIsNone(result["poseAdvances"])
        self.assertEqual(result["poseCoverage"],0)
        self.assertEqual((result["allocations"],result["lost"],result["tileMiB"]),(1,1,2))
        data[19]["recycled"] = 8
        with self.assertRaises(ValueError):
            measure(data, 0, 3)
        self.assertEqual(result["cold"],1)

    def test_reject_failures_and_bad_mesh_counts(self):
        for key,value in (("failed",1), ("reused",11), ("geometry",0), ("w",500)):
            data = [sample(i) for i in range(181)]
            data[12][key] = value
            with self.assertRaises(ValueError):
                measure(data, 0, 3)

    def test_summary_does_not_treat_missing_observations_as_zero(self):
        rows = [dict(long=1, scenes=20, lost=0, allocations=3, poseAdvances=None),
                dict(long=5, scenes=24, lost=2, poseAdvances=15)]
        self.assertEqual(group(rows), dict(long=6, scenes=22, lost=2,
                                           allocations=None, poseAdvances=None))
        with self.assertRaises(ValueError):
            group([])

    def test_match_equal_seconds_and_weight_controls_once(self):
        data = [sample(i) for i in range(181)]
        candidate = windows(data, 0, 2)
        c1 = windows([dict(row, calls=155 if row["s"] < 1 else 180) for row in data], 0, 2)
        c2 = windows([dict(row, calls=145 if row["s"] < 1 else 151) for row in data], 0, 2)
        self.assertEqual([a["draws"] for a, b in match(candidate, [c1, c2])], [150, 151])
        self.assertEqual(len(match(candidate, [c1])), 1)
        self.assertFalse(match(candidate, [c2], 0))
        with self.assertRaises(ValueError):
            match(candidate, [windows([dict(r, requestedHz=80) for r in data], 0, 2)])
        with self.assertRaises(ValueError):
            match(candidate, [])


if __name__ == "__main__":
    unittest.main()
