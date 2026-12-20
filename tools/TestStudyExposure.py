import unittest
import numpy as np

from StudyExposure import matching_controls, report


class ExposureTest(unittest.TestCase):
    def setUp(self):
        self.pre = np.full((8, 16, 3), 41, np.int16)
        self.post = self.pre.copy()
        self.post[:, 5:9] = [255, 49, 71]
        self.world = 2*self.post
        self.world[:, 5:9] = [236, 106, 149]
        self.depth = np.ones(self.pre.shape[:2], np.float32)
        self.curve = np.zeros((7, 3), np.float32)

    def match(self):
        return matching_controls(self.pre, self.post, self.depth, self.world)

    def test_hidden_foreground_never_contributes_to_control(self):
        n, ids, expected = self.match()
        self.assertEqual(n, 32)
        self.assertEqual(len(ids), 32)
        self.assertEqual(report(self.pre, self.curve, ids, expected)['above8'], 32)
        self.assertEqual(report(2*self.pre, self.curve, ids, expected)['p95'], 0)
        self.assertEqual(report(self.world, self.curve, ids, expected)['above8'], 32)

    def test_same_colour_wall_is_not_sky(self):
        self.depth[:, :4] = .3
        self.depth[:, 9:] = .8
        self.world[self.depth < .99] = 10
        _, ids, expected = self.match()
        self.assertEqual(len(ids), 32)
        self.assertTrue((expected == 82).all())
        self.depth[:, 4] = np.nan
        self.assertEqual(len(self.match()[1]), 0)

    def test_unsupported_and_ambiguous_have_no_score(self):
        self.pre[:, 5:9] = 42
        n, ids, expected = self.match()
        self.assertEqual(n, 32)
        self.assertEqual(report(self.pre, self.curve, ids, expected), {})
        self.pre[:] = 41
        self.world[:4] = 77
        self.assertEqual(len(self.match()[1]), 0)
        self.post[:] = self.pre
        self.assertEqual(self.match()[0], 0)

    def test_input_shape(self):
        with self.assertRaises(ValueError):
            matching_controls(self.pre, self.post, self.depth[:3], self.world)


if __name__ == '__main__':
    unittest.main()
