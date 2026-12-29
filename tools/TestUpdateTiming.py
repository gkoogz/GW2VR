import unittest

from TestSceneTiming import sample
from UpdateTiming import analyze, builder, capture


def records():
    rows = []
    for i in range(270):
        scans, builds, passes = i // 4, i // 5, (i // 3) * 6
        r = dict(sample(i), scanCount=scans, makeCount=builds, eyePasses=passes,
                 issueUs=passes * 500, eyeDraws=passes * 105, uniformBytes=builds * 8192,
                 uniformRanges=builds * 3, psOffered=1000 + scans * 10, psRepeated=scans * 7,
                 psSkipped=scans, psPacked=builds * 5, psSaved=scans * 2048)
        r.update({k: scans * 1500 for k in capture.split()})
        r.update({k: builds * 750 for k in builder.split()})
        rows.append(r)
    return rows


class UpdateTimingTest(unittest.TestCase):
    def test_different_clocks_and_partial_window(self):
        for start in (0, 1, 1.2):
            info = analyze(records(), start, 3)
            self.assertEqual((info["issuePerPair"], info["issueMs"], info["drawsPerPass"]), (3, .5, 105))
            self.assertEqual((info["stageMs"], info["geometryMs"], info["uniformKiB"]), (1.5, .75, 8))
            self.assertEqual((info["psOffered"], info["psRepeated"], info["psPacked"], info["psKiB"]),
                             (10, 7, 5, 2))

    def test_reset_invalidates_the_result(self):
        rows = records()
        rows[140]["psOffered"] = 0
        with self.assertRaisesRegex(ValueError, "Counter reset"):
            analyze(rows, 0, 3)

    def test_no_progress_is_not_free_work(self):
        with self.assertRaisesRegex(ValueError, "No complete"):
            analyze([dict(r, makeCount=3) for r in records()], 0, 3)


if __name__ == "__main__":
    unittest.main()
