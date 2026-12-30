import unittest
from TestBenchStages import fixture
from BenchStages import Union
from StageObserver import balanced, differences, groups


def one(arm,inject=0.,drop=False):
    rows,jobs,stamps = fixture(arm)
    rows = [r for r in rows if 8<=r["s"]<26]
    times = [r["submit"] for r in rows]
    workers = [j for j in jobs if j["eye"]==2 and
               times[0]<=j["start"]-j["shift"] and j["end"]-j["shift"]<=times[-1]]
    for j in workers:
        if j["stageSample"]:
            j["end"]+=inject
    if drop:
        next(j for j in workers if j["id"]==200)["stageSample"]=0
    return groups(workers,stamps,times,rows,arm,Union([]))


class ObserverChecks(unittest.TestCase):
    def test_injected_sample_shift_and_reverse(self):
        for order in ("ABBA","BAAB"):
            sets = [one(a,.4 if a=="B" else 0.)[0] for a in order]
            common = balanced(sets)
            self.assertTrue(common["usable"])
            self.assertEqual(set(common["commonExposure"]),{"8"})
            result = differences(common["means"],order)
            self.assertAlmostEqual(result["gpu0minus23"]["shift"],.4)
            self.assertAlmostEqual(result["gpuAll"]["shift"],.1)
            self.assertEqual(result["gpu1"]["shift"],0)

    def test_cadence_and_phase_edges(self):
        groups,lost = one("A",drop=True)
        self.assertGreater(lost["cadence"],0)
        self.assertGreater(lost["turnBoundary"],0)
        self.assertGreater(lost["end"],0)
        self.assertIn("glance60",{key[-2] for key in groups})

    def test_dissimilar_paths_refused(self):
        a = {(8,1):[{"gpu":10}]*25}
        b = {(6,2):[{"gpu":11}]*25}
        result = balanced([a,b,b,a])
        self.assertEqual(result["common"],0)
        self.assertFalse(result["usable"])

    def test_global_shift_cancels_in_negative_control(self):
        a = dict(gpu0=10,gpu23=10,gpu0minus23=0)
        b = dict(gpu0=11,gpu23=11,gpu0minus23=0)
        result = differences([a,b,b,a],"ABBA")
        self.assertTrue(result["gpu0"]["sameDirectionBeyondSpread"])
        self.assertFalse(result["gpu0minus23"]["sameDirectionBeyondSpread"])


if __name__=="__main__":
    unittest.main()
