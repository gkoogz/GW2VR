import unittest

from CollectionTiming import analyze, phases
from TestSceneTiming import sample


def observations():
    rows = []
    for i in range(270):
        sampled = 50 + i // 8
        row = dict(sample(i), coPosts=i, coSamples=sampled, coColorPosts=sampled, coOverflow=0,
                   boundDraws=i, boundRequests=i*24, boundCalls=i*9, boundSlots=i*14)
        for k in phases:
            row["co" + k + "Us"] = sampled * (4000 if k == "Color" else 1000)
            row["co" + k + "N"] = sampled * 10
        rows.append(row)
    return rows


class CollectionTest(unittest.TestCase):
    def test_refusals_are_included_in_prelight(self):
        rows = observations()
        original = analyze(rows, 0, 3)
        self.assertNotIn("ViewportMs", original)
        for r in rows:
            r.update(coViewportN=r["coSamples"]*7, coViewportUs=r["coSamples"]*130)
        measured = analyze(rows, 0, 3)
        self.assertEqual((measured["ViewportMs"], measured["ViewportN"]), (.13, 7))
        self.assertEqual(measured["gatesMs"], original["gatesMs"])
        with self.assertRaisesRegex(ValueError, "enclosing"):
            analyze([dict(r, coViewportN=r["coSamples"]*11) for r in rows], 0, 3)

    def test_nested_elapsed_and_unsampled_query_scope(self):
        sample = analyze(observations(), 0, 3)
        self.assertEqual((sample["outerMs"], sample["gatesMs"], sample["PickupMs"]), (6, 1, 1))
        self.assertEqual((sample["ResidentMatN"], sample["queriesPerMaterial"], sample["queriesSavedPct"]),
                         (10, 9, 62.5))

    def test_bad_interval_rejected(self):
        rows = observations()
        rows[60]["coSurfaceUs"] = 0
        with self.assertRaisesRegex(ValueError, "Counter reset"):
            analyze(rows, 0, 3)
        with self.assertRaisesRegex(ValueError, "Incomplete posts"):
            analyze([dict(r, coOverflow=int(i > 40)) for i, r in enumerate(observations())], 0, 3)

    def test_split_uses_attempts_not_posts_or_successes(self):
        rows = [dict(r, plainDraws=i*8, plainNs=i*16000, plainGood=i*6, plainSurface=i*4,
                     groupDraws=i*12, groupNs=i*18000, groupGood=i*9, groupSurface=i*6)
                for i, r in enumerate(observations())]
        value = analyze(rows, 0, 3)
        self.assertEqual((value["plainUs"], value["groupUs"], value["groupSavedPct"]), (2, 1.5, 25))
        self.assertEqual((value["groupGoodPct"], value["plainSurfacePct"]), (75, 50))
        rows[-2]["groupDraws"] = 0
        with self.assertRaisesRegex(ValueError, "Counter reset"):
            analyze(rows, 0, 3)

    def test_no_split_does_not_imply_zero_cost(self):
        rows = [dict(r, plainDraws=0, groupDraws=0) for r in observations()]
        for source in (rows, observations()):
            self.assertNotIn("groupSavedPct", analyze(source, 0, 3))


if __name__ == "__main__":
    unittest.main()
