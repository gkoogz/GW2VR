"""A skipped step or changing scene must never count as a repeat."""
import unittest

import numpy as np

from MeasureLightReuse import transitions


class LightReuseTests(unittest.TestCase):
    def setUp(self):
        self.pairs = np.array([(10,), (10,), (10,), (11,), (11,), (12,), (12,)], dtype=[('seq', 'i4')])
        self.keys = np.arange(len(self.pairs))
        self.adjacent = np.ones(len(self.keys)-1, bool)
        modes = [1, 2, 2, 1, 2, 0, 0]
        self.steps = np.array([(k, eye, self.pairs[k]['seq'], m)
                               for k, m in enumerate(modes) for eye in (0, 1)])

    def find(self, control=False, eye=0):
        return transitions(self.steps, self.pairs, self.keys, self.adjacent, eye, control)

    def test_both_eyes_have_first_reads(self):
        for eye in (0, 1):
            np.testing.assert_array_equal(self.find(False, eye), [0, 3])
            np.testing.assert_array_equal(self.find(True, eye), [5])

    def test_repeat_in_different_scene_is_ineligible(self):
        self.steps[4, 3] = 1
        self.steps[6, 3] = 2
        np.testing.assert_array_equal(self.find(), [0])
        np.testing.assert_array_equal(self.find(eye=1), [0, 3])

    def test_skip_or_delay(self):
        self.keys = np.delete(self.keys, 1)
        self.adjacent = self.adjacent[1:]
        np.testing.assert_array_equal(self.find(), [2])
        self.adjacent[2] = False
        with self.assertRaises(ValueError):
            self.find()

    def test_no_direct_repeat_chain(self):
        self.steps[:, 3] = 0
        np.testing.assert_array_equal(self.find(True), [0, 3, 5])
        with self.assertRaises(ValueError):
            self.find()

    def test_reject_malformed_or_missing(self):
        original = self.steps.copy()
        for col, value in enumerate((3, 2, 18, 7)):
            self.steps = original.copy()
            self.steps[2, col] = value
            with self.assertRaises(ValueError):
                self.find()
        self.steps = np.delete(original, 2, axis=0)
        with self.assertRaises(ValueError):
            self.find()


if __name__ == '__main__':
    unittest.main()
