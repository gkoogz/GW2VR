import unittest

from PairRoomTiming import analyze
from TestSceneTiming import sample


def data():
    for i in range(270):
        n = i // 3
        yield dict(sample(i), prPeriods=n, prTotalUs=25000*n, prSubmitUs=7000*n, prFlightUs=14000*n,
                   prIdleUs=4000*n, prRoomUs=1100*n, prTailUs=1300*n, prUseful=n//2, prEarly=n//5,
                   prPacket=n//10, prShift=n//10, coPosts=7*n,
                   dbControlDraws=3000*n, dbControlAdmit=1500*n, dbControlMaterial=750*n,
                   dbControlUs=6000*n, dbPilotDraws=4000*n, dbPilotAdmit=2000*n,
                   dbPilotMaterial=1000*n, dbPilotUs=7000*n, dbTargets=4000*n, dbPixels=750*n)


class PairRoomTimingTest(unittest.TestCase):
    def test_timing(self):
        r = analyze(list(data()), 0, 3)
        self.assertEqual((r["TotalMs"], r["RoomMs"], r["TailMs"]), (25, 1.1, 1.3))
        self.assertEqual((r["ControlUs"], r["PilotUs"], r["dbEstimatedMs"]), (2, 1.75, 0.25))
        self.assertEqual((r["dbSavedPct"], r["ControlAdmitPct"], r["PilotMaterialPct"]), (12.5, 50, 25))

    def test_no_draw_comparison(self):
        rows = [dict(r, dbPilotDraws=0) for r in data()]
        self.assertNotIn("dbEstimatedMs", analyze(rows, 0, 3))
        rows[67]["prTotalUs"] = 0
        with self.assertRaisesRegex(ValueError, "Counter reset"):
            analyze(rows, 0, 3)

    def test_distinct_scene_and_pose_cost(self):
        rows = list(data())
        for i, r in enumerate(rows):
            for prefix, samples in (("piNew", i), ("piAgain", i // 2)):
                r[prefix + "N"] = samples
                for phase in ("Prepare", "Images", "Left", "Right", "Retire", "Flush"):
                    r[prefix + phase + "Us"] = 1000 * i
        stats = analyze(rows, 0, 3)
        self.assertEqual(stats["piNewLeftMs"], 1)
        self.assertAlmostEqual(stats["piAgainLeftMs"], 2.0, delta=.03)

    def test_prepare_breakdown_keeps_new_and_repeated_draws_separate(self):
        rows = list(data())
        self.assertNotIn("ppNewN", analyze(rows, 0, 3))
        for i, r in enumerate(rows):
            for prefix, samples in (("ppNew", i), ("ppAgain", 0)):
                r[prefix + "N"] = samples
                for phase in ("Entry", "Adopt", "Import", "Seat", "Animate", "Survey", "Finish"):
                    r[prefix + phase + "Us"] = (400 if phase == "Animate" else 10) * samples
        result = analyze(rows, 0, 3)
        self.assertEqual(result["ppNewAnimateMs"], .4)
        self.assertEqual(result["ppNewAdoptMs"], .01)
        self.assertEqual(result["ppAgainN"], 0)
        self.assertNotIn("ppAgainAnimateMs", result)
        rows[19]["ppNewAdoptUs"] = 1
        with self.assertRaisesRegex(ValueError, "Counter reset"):
            analyze(rows, 0, 3)

    def test_no_early_admissions_keep_independent_metrics(self):
        periods = ("Periods", "TotalUs", "SubmitUs", "FlightUs", "IdleUs", "RoomUs", "TailUs",
                   "Useful", "Early", "Packet", "Shift")
        rows = [dict(r, **{"pr" + k: 0 for k in periods}) for r in data()]
        stats = analyze(rows, 0, 3)
        self.assertEqual((stats["periods"], stats["dbEstimatedMs"]), (0, 0.25))
        self.assertNotIn("TotalMs", stats)
        self.assertNotIn("UsefulPct", stats)
        self.assertGreater(stats["pairs"], 0)


if __name__ == "__main__":
    unittest.main()
