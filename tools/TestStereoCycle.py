import unittest

from StereoCycle import PHASES, match, cycles, summarize


def inputs():
    rows, stamps = [], []
    for j in range(3):
        time = 1000. + 20*j
        rows.append(dict(s=10+.02*j, projected=1, geometry=1, failed=0, adTick=30+2*j,
                         adBegan=time, adIssued=time+7, adCompleted=time+18, submit=time+19,
                         scene=12+j//2, pair=1000+j))
        stamps.append(dict(id=111+j, eye=2, issued=time+2, finished=time+6.99, handed=time+4,
                           start=time+125, end=time+137, shift=120., seen=time+21, kind=1 if j==1 else 2))
    return rows, stamps


class TestStereoCycle(unittest.TestCase):
    def test_held_and_async(self):
        rows, stamps = inputs()
        rows.insert(1, dict(rows[0], s=10.012, submit=1031.5))
        stamps += [dict(stamps[1], eye=0), dict(stamps[2], eye=1)]
        pairs = match(rows, stamps[::-1], 10, 26)
        data, missed = cycles(pairs)
        self.assertEqual((len(data), missed), (2, 0))
        self.assertEqual([item["fresh"] for item in data], [True, False])
        stats = summarize(data)
        self.assertEqual([stats[k] for k in PHASES], [2, 3, 12, 1, 2])
        self.assertEqual(stats["cycle"], sum(stats[k] for k in PHASES))
        self.assertEqual((stats["issue"], stats["display"], stats["cycle95"]), (7, 1, 20))

    def test_interrupted(self):
        rows, stamps = inputs()
        stamps[-1]["id"] += 1
        data, missed = cycles(match(rows, stamps, 10, 26))
        self.assertEqual((len(data), missed), (1, 1))
        with self.assertRaises(ValueError):
            cycles(match(rows[:1], stamps, 10, 26))

    def test_wrong_job(self):
        rows, stamps = inputs()
        for other in (stamps[1:], stamps+[stamps[1]], stamps[:1]+[dict(stamps[1], finished=1029)]+stamps[2:]):
            with self.assertRaises(ValueError):
                match(rows, other, 10, 26)

    def test_missing_proof(self):
        rows, stamps = inputs()
        for changes in (dict(shift=0), dict(shift=125), dict(end=1139), dict(kind=3)):
            with self.assertRaises(ValueError):
                match(rows, [dict(stamps[0], **changes)]+stamps[1:], 10, 26)
        for changes in (dict(adCompleted=1041), dict(adTick=0), dict(projected=0), dict(failed=1)):
            with self.assertRaises(ValueError):
                match([dict(rows[0], **changes)]+rows[1:], stamps, 10, 26)

    def test_reordered_pair_or_edited_hold(self):
        rows, stamps = inputs()
        for changes in (dict(adBegan=1016), dict(adTick=28), dict(adTick=30), dict(scene=13, adTick=30)):
            with self.assertRaises(ValueError):
                match([rows[0], dict(rows[1], **changes)], stamps, 10, 26)


if __name__ == "__main__":
    unittest.main()
