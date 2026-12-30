import unittest
from AlternatingTiming import scores
from ReversalTiming import compare, reversals
from TestAlternatingTiming import stream


class Reversal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = scores(stream(1))
        cls.b = scores(stream(2))

    def test_cross_time(self):
        for u, v in ((self.a, self.b), (self.b, self.a)):
            items, = reversals([u, v])
            self.assertEqual(len(items), 4)
            self.assertIs(items[0][0][0], u[1][0][0])
            self.assertIs(items[0][0][1], v[1][0][1])
            self.assertIs(items[0][1][0], v[1][0][0])
            self.assertIs(items[0][1][1], u[1][0][1])
            n, (a, b) = compare(items, True)
            self.assertEqual((n,a["handoffs"],b["handoffs"]), (4,34,2))
            self.assertEqual(a["poseCoverage"], b["poseCoverage"])

    def test_matched_only_drops_the_whole_block(self):
        items, = reversals([self.a, self.b])
        p, q = items[0]
        items[0] = ((p[0],dict(p[1],draws=0)), q)
        self.assertEqual(compare(items)[0], 4)
        self.assertEqual(compare(items, True)[0], 3)
        with self.assertRaises(ValueError):
            compare(items[:1], True)

    def test_reject_incomplete_or_mixed(self):
        a, b = self.a, self.b
        for group in ([], [a], [a, a], [b, b], [a, b, b],
                      [a, (b[0], b[1][:2])], [a, ((2,2,1821,1821,80,0), b[1])]):
            with self.assertRaises(ValueError):
                list(reversals(group))
