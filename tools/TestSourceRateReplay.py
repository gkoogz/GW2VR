import unittest

from SourceRateReplay import requested


class Replay(unittest.TestCase):
    def setUp(self):
        self.r = [dict(s=3.99+.01*i, predict=2500.+10*i+.0009, submit=2600.+10*i, pairAge=20.,
                       source=10+i, projected=True, geometry=True, stage=False, thread=True,
                       failed=False, requestedHz=100, pair=2500000+(max(0, i-2))*10000)
                  for i in range(4)]

    def test_original_request_including_before_window(self):
        self.assertEqual(requested(self.r), [(2590., 1, 10., 10), (2610., 1, 10., 11)])

    def test_invalid_or_missing(self):
        for key, value in (("pair", 2510040), ("pairAge", 60), ("failed", True),
                           ("stage", True), ("thread", False), ("projected", False)):
            with self.subTest(key=key):
                with self.assertRaises(ValueError):
                    requested(self.r[:-1]+[dict(self.r[-1], **{key: value})])
        with self.assertRaises(ValueError):
            requested(self.r[1:])
        with self.assertRaises(ValueError):
            requested([self.r[0]]*2)
        self.r[1]["source"] = 7
        with self.assertRaises(ValueError):
            requested(self.r)


if __name__ == "__main__":
    unittest.main()
