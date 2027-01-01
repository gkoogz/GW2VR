import unittest

import numpy as np

from BenchDepthDetail import match, levels, summary, luma


class Detail(unittest.TestCase):
    def setUp(self):
        self.rng = np.random.default_rng(1)
        self.a = self.rng.uniform(23, 201, size=(140, 152)).astype("float32")
        self.inside = np.zeros_like(self.a, dtype=bool)
        self.inside[8:-7, 18:-14] = True

    def test_paired(self):
        for dx, dy in ((0, 0), (4, -4), (-3, 2), (-1, 0)):
            b = np.roll(self.a, shift=(dy, dx), axis=(0, 1)) * .7 + 31
            n, textured, shifts = match(self.a, b, self.inside)
            self.assertGreater(n, 25)
            self.assertEqual(len(shifts), textured)
            self.assertEqual(len(shifts), n)
            self.assertTrue(np.all(shifts[:, :2] == [dx, dy]))

    def test_unobserved(self):
        b = self.a.copy()
        b[self.inside] = 30
        n, textured, shifts = match(self.a, b, self.inside)
        self.assertGreater(n, 25)
        self.assertEqual(len(shifts), 0)
        nothing = summary([(n, textured, shifts, np.empty(0))])
        self.assertNotIn("dxMedian", nothing)
        self.assertNotIn("flatShift", nothing)
        self.assertEqual(match(b, b, self.inside)[1], 0)
        # Identical, high contrast exterior must not produce a match.
        thin = np.zeros_like(self.inside)
        thin[:, 50:65] = True
        self.assertEqual(match(self.a, self.a, thin)[0], 0)

    def test_brightness(self):
        self.assertAlmostEqual(float(luma(np.full((1, 1, 3), 20))[0, 0]), 20., places=4)
        a = self.a*0 + 55
        b = a.copy()
        b[self.inside] += 25
        result = levels(a, b, self.inside, ~self.inside)
        self.assertGreater(len(result), 0)
        self.assertTrue((result == 25).all())
        self.assertEqual(len(levels(b, b, self.inside, ~self.inside)), 0)
        with self.assertRaises(ValueError):
            levels(a, b, self.inside, self.inside)


if __name__ == "__main__":
    unittest.main()
