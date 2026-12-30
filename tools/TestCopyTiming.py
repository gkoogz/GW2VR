import unittest
from CopyTiming import analyze, merge, overlap


def rows():
    for i in range(8):
        for c, duration, offset in ((0, 9, 0), (1, 2, 2), (2, 5, 3)):
            a = 10*i + offset
            yield dict(eye=c, id=i+1, issued=a, start=100+a, end=100+a+duration, seen=a+duration+5,
                       vertices=100*(i%2), poses=int(not (i%2)), copies=50, known=50, duplicates=0,
                       twice=0, immutable=0, aliases=2)


class CopyTime(unittest.TestCase):
    def test_union(self):
        intervals = merge([(2,6), (3,4), (5,8), (11,12)])
        self.assertEqual(intervals, [(2,8), (11,12)])
        self.assertEqual(overlap(intervals,6,11.5),2.5)
        mode,b,times,rates = analyze(list(rows()), 20, 60)
        self.assertEqual(mode,0)
        self.assertEqual(rates,[100,100,100])
        self.assertEqual(len(b["animation"]),2)
        self.assertEqual(len(b["world"]),2)
        self.assertEqual(b["world"][0]["ms"],3)
        self.assertGreater(times["worker"]+times["display"],times["vr"])

    def test_reject(self):
        for changes in (dict(duplicates=40,twice=1), dict(known=60), dict(id=30), dict(aliases=70)):
            data = list(rows())
            data[9].update(changes)
            with self.assertRaises(ValueError):
                analyze(data,20,60)
