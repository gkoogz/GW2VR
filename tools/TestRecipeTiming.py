import unittest

from RecipeTiming import analyze, fields


def fixture(counts=(1, 105, 100, 2, 80, 35, 90, 60, 30, 10, 2, 400)):
    return [dict(s=i / 80, projected=1, **{"ra" + k: n * (15 + i // 3)
                for k, n in zip(fields, counts)}) for i in range(93)]


class RecipeTimingTest(unittest.TestCase):
    def test_partition(self):
        r = analyze(fixture(), 0, 2)
        self.assertEqual([r[k + "Pct"] for k in ("miss", "newMap", "newLocal", "cameraOnly", "exact")],
                         [20, 20, 30, 20, 10])
        self.assertEqual((r["frames"], r["auditMs"], r["bytesPct"], r["strictPct"]),
                         (30, 0.4, 35, 2))

    def test_torn_boundary(self):
        rows = fixture()
        rows[-1]["raFrames"] += 1
        self.assertEqual(analyze(rows, 0, 2)["frames"], 30)

    def test_row_model_includes_misses_and_run_headers(self):
        rows = [dict(r, raAllRows=100*f, raLinkedRows=60*f, raDirtyRows=10*f,
                     raPatches=4*f, raDirtyWords=27*f)
                for r in fixture() for f in [r["raFrames"]]]
        result = analyze(rows, 0, 2)
        self.assertEqual((result["KBperFrame"], result["savedKB"], result["savedPct"]), (1.6, .784, 49))
        for r in rows:
            r["raDirtyWords"] = 41 * r["raFrames"]
        with self.assertRaisesRegex(ValueError, "patch counts"):
            analyze(rows, 0, 2)

    def test_bad_counters(self):
        rows = fixture()
        rows[45]["raReady"] = 0
        with self.assertRaisesRegex(ValueError, "reset"):
            analyze(rows, 0, 2)
        with self.assertRaisesRegex(ValueError, "Incoherent"):
            analyze(fixture((1, 105, 100, 2, 80, 35, 90, 60, 30, 10, 11, 400)), 0, 2)
        with self.assertRaisesRegex(ValueError, "No admitted"):
            analyze(fixture([0] * len(fields)), 0, 2)


if __name__ == "__main__":
    unittest.main()
