from unittest import TestCase, main

from DriverCost import analyze


def fixture():
    rows = []
    for i in range(81):
        r = dict(s=i/80, submit=100+12.5*i, stage=0, projected=1, geometry=1,
                 failed=0, thread=1, sfMode=2, pcDropped=0, pcPosts=i,
                 sfPairs=i, sfCalls=2*i, sfMarks=34*i, sfGuard=0, sfUs=3000*i,
                 pcMapInputsUs=600*i, pcGatherUs=400*i, pcMapImagesUs=150*i,
                 pcHudLabelsUs=640*i, prPeriods=i, prSubmitUs=7000*i,
                 prTotalUs=26000*i, prFlightUs=18000*i, prIdleUs=1000*i)
        for family in ("New", "Again"):
            n = i if family == "New" else 0
            for field, k in zip(("N", "PrepareUs", "LeftUs", "RightUs", "FlushUs"),
                                (1, 1800, 3100, 1800, 300)):
                r["pi"+family+field] = k*n
        for k in ("Fused", "Rows", "Skipped", "Busy", "Retries", "Cancelled"):
            r["ib"+k] = 0
        rows.append(r)
    return rows


class TestDriverCost(TestCase):
    def test_compare(self):
        out = analyze(fixture(), 0, 1)
        for k, v in dict(mode=2, submitted=80, calls=2, marks=34, inputMs=1, flushMs=3,
                         serialSubmitMs=7, serialFlightMs=18, NewLeft=3.1, AgainLeft=0).items():
            self.assertAlmostEqual(out[k], v, msg=k)

    def test_overlap_is_separate_from_serial(self):
        rows = fixture()
        for i,r in enumerate(rows):
            r.update(tlMode=2, tlInit=1, tlUnsupported=0, tlSent=i, tlPriorLeft=i,
                     tlProven=i, tlOverlap=i//2, tlLate=0, tlBlocked=2*i, tlBackoff=0,
                     tlCycleUs=20000*i, tlIntervals=i, tlSubmittedUs=6500*i,
                     tlObservedUs=28000*i)
        out=analyze(rows,0,1)
        self.assertEqual(out["cycleMs"], 20)
        self.assertEqual(out["serialTotalMs"], 26)
        self.assertEqual(out["workerObservedMs"], 28)
        self.assertEqual(out["Overlap"],39)
        for i,r in enumerate(rows):
            r.update(tlRequested=2,tlApplied=2,tlSwapWaits=0,tlSwapUs=0,
                     tlPreparing=i//2,tlRetired=i//4,tlWaitUs=(i//2)*500)
        out=analyze(rows,0,1)
        self.assertEqual(out["prepared"],39)
        self.assertEqual(out["retiredBeforeDraw"],19)
        self.assertEqual(out["waitBeforeDrawMs"],.5)
        for k, v in (("tlRetired",40),("tlPreparing",43),("tlWaitUs",-1)):
            edited=[dict(row) for row in rows]
            edited[79][k]=v
            with self.assertRaises(ValueError):
                analyze(edited,0,1)
        for k in ("tlMode", "tlProven", "tlInit", "tlSent"):
            copy=[r.copy() for r in rows]
            copy[79][k]=0
            with self.assertRaises(ValueError, msg=k):
                analyze(copy,0,1)

    def test_reject(self):
        for k, v in (("sfMode", 0), ("stage", 1), ("sfUs", 0), ("sfMarks", 0),
                     ("failed", 1), ("thread", 0), ("submit", 0), ("sfCalls", 9000),
                     ("piAgainLeftUs", 12), ("pcDropped", 1), ("sfGuard", 100),
                     ("prIdleUs", float("nan"))):
            rows = fixture()
            rows[79][k] = v
            with self.assertRaises(ValueError, msg=k):
                analyze(rows, 0, 1)

    def test_require_full_interval_and_control(self):
        rows = fixture()
        with self.assertRaises(ValueError):
            analyze(rows[:60], 0, 1)
        for row in rows:
            row["sfMode"] = 0
        with self.assertRaises(ValueError):
            analyze(rows, 0, 1)
        for row in rows:
            row["sfCalls"] = row["sfMarks"]
        self.assertEqual(analyze(rows, 0, 1)["calls"], 34)

    def test_priority_receipt(self):
        rows=fixture()
        for i,r in enumerate(rows):
            r.update(tlRequested=0,tlApplied=0,tlSwapWaits=i,tlSwapUs=i*1500)
        self.assertEqual(analyze(rows,0,1)["swapMs"],118.5)
        rows[34]["tlApplied"]=2
        with self.assertRaises(ValueError):
            analyze(rows,0,1)


if __name__ == "__main__":
    main()
