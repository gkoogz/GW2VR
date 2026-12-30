import unittest

from SceneDelivery import SOURCE
from SceneHolds import measure, runs
from TestSceneDelivery import delivery


def trial():
    rows, jobs = delivery()
    # One earlier complete pair, then two pairs share the middle scene.
    first = dict(rows[0], s=9.98, scene=11, sdScene=11, adTick=28, pair=999)
    for k in SOURCE + "sdRequest sdFirst sdDue adBegan adIssued adCompleted submit".split():
        first[k] -= 20
    job = dict(jobs[0], id=110)
    for k in "issued finished handed start end seen".split():
        job[k] -= 20
    jobs.insert(0, job)
    rows[-1].update(sdPicked=1014, sdUploaded=1018, sdBuilt=1023)
    result = [first]
    for row in rows:
        result.append(row)
        result.append(dict(row, s=row["s"]+.01, submit=row["submit"]+10))
    for i, row in enumerate(result):
        row.update(pairAge=20, inQuiet=int(i >= 1), inQuietLate=0, inQuietMs=975 if i else 0,
                   marginTried=0, marginNew=0, marginOld=0, marginMs=0)
    return result, jobs


class TestSceneHolds(unittest.TestCase):
    def test_full_intervals_only(self):
        rows, jobs = trial()
        self.assertEqual(runs(rows, "scene"), [(1, 5)])
        result = measure(rows, jobs, 9.98, 10.06)
        self.assertEqual(result["scenes4"], 1)
        self.assertEqual(result["pairs4"], 0)
        self.assertEqual(result["maxSceneMs"], 40)
        self.assertEqual(result["sceneFirst50"], 69)
        self.assertEqual(result["sceneFirst95"], 69)
        self.assertEqual(result["pairFirst50"], 19)
        self.assertEqual(result["pairFirst95"], 19)
        self.assertEqual(result["scene4DuringQuiet"], 1)
        self.assertEqual(result["inQuiet"], 1)
        self.assertEqual(result["redraws"], 1)
        self.assertEqual(result["scene4DuringBuild"], 1)
        self.assertEqual(result["remaining50"], 3)

    def test_quiet_stamp_is_between_source_frames(self):
        for when in (0, 955, 990, 1025):
            rows, jobs = trial()
            for row in rows:
                row["inQuietMs"] = when
            self.assertEqual(measure(rows, jobs, 9.98, 10.06)["scene4DuringQuiet"], 0)

    def test_no_deferral_clock_is_unknown(self):
        rows, jobs = trial()
        del rows[-1]["inQuietMs"]
        with self.assertRaises(ValueError):
            measure(rows, jobs, 9.98, 10.06)
        for row in rows[:-1]:
            del row["inQuietMs"]
        self.assertNotIn("scene4DuringQuiet", measure(rows, jobs, 9.98, 10.06))

    def test_invalid_windows(self):
        for k, value in (("inQuiet", 0), ("inQuietLate", .3), ("submit", 1019),
                         ("marginMs", 5), ("marginOld", 4)):
            rows, jobs = trial()
            rows[-1][k] = value
            with self.subTest(k=k), self.assertRaises(ValueError):
                measure(rows, jobs, 9.98, 10.06)

    def test_missing_or_fractional_policy(self):
        for changed in (False, True):
            rows, jobs = trial()
            for row in rows:
                row["fitBuild"] = .5 if changed else 0
            if not changed:
                del rows[0]["fitBuild"]
            with self.assertRaises(ValueError):
                measure(rows, jobs, 9.98, 10.06)

    def test_no_complete_scene(self):
        rows, jobs = trial()
        with self.assertRaisesRegex(ValueError, "two changes"):
            measure(rows, jobs, 10, 10.06)


if __name__ == "__main__":
    unittest.main()
