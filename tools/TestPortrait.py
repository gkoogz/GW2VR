"""Numerical controls for the raw character preview check."""
import unittest

import cv2
import numpy as np

from MeasurePortrait import measure


def pair(first, second, vertical=0):
    rng = np.random.default_rng(49)
    art = np.full((360, 600, 3), 90, dtype=np.uint8)
    left, right = art.copy(), art.copy()
    for x, dx in ((130, first), (340, second)):
        patch = rng.integers(132, 239, (220, 128, 3), dtype=np.uint8)
        left[70:290, x:x+128] = patch
        right[70+vertical:290+vertical, x-dx:x-dx+128] = patch
    return art, left, right


class Preview(unittest.TestCase):
    def test_identical_and_uniform_translation(self):
        for amount in (0, 4, -3):
            result = measure(*pair(amount, amount))
            self.assertFalse(result['relief'])

    def test_two_depths(self):
        result = measure(*pair(4, -2))
        self.assertTrue(result['relief'])
        lo, _, hi = result['horizontal_p10_p50_p90_px']
        self.assertAlmostEqual(lo, -2, delta=.1)
        self.assertAlmostEqual(hi, 4, delta=.1)
        self.assertEqual(result['outer_changed'], 0)

    def test_missing_component(self):
        art, left, right = pair(4, -2)
        central = left.copy()
        left[70:290, 130:258] = art[70:290, 130:258]
        covered = measure(art, left, right, central)['coverage']
        self.assertGreater(covered['left']['largest_island'], 20000)
        self.assertEqual(covered['right']['unmatched'], 0)

    def test_vertical_error(self):
        result = measure(*pair(4, -2, 2))
        self.assertFalse(result['relief'])
        self.assertGreater(result['vertical_p90_px'], 1.5)

    def test_margin_and_size(self):
        art, left, right = pair(4, -2)
        right[:, :8] = 250
        self.assertEqual(measure(art, left, right)['outer_changed'], 8*len(art))
        with self.assertRaises(ValueError):
            measure(art, left[:-1], right)


if __name__ == '__main__':
    cv2.setNumThreads(1)
    unittest.main()
