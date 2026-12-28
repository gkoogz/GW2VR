"""Rely on measured depths and independent corners when diagnosing a jump."""
import unittest

import cv2
import numpy as np

from MeasureSceneSlip import rigid_motion


class TestRigidity(unittest.TestCase):
    def test_independent_features(self):
        rng = np.random.default_rng(618)
        z = rng.uniform(3, 120, 124)
        world = np.column_stack((rng.uniform(-.6, .8, len(z)), rng.uniform(-.3, .2, len(z)), np.ones(len(z))))*z[:, None]
        lens = np.tile([[912., 0, 940], [0, -874, 777], [0, 0, 1]], (len(z), 1, 1))
        lens[:, 0, 2] -= np.arange(len(z)) % 4 * 300
        train = np.arange(len(z)) % 2 == 1
        truth = cv2.Rodrigues(np.array([.009, -.008, .004]))[0]
        translation = np.array([.056, -.003, .062])
        h = np.einsum('nij,nj->ni', lens, world @ truth.T + translation)
        observed = h[:, :2]/h[:, 2:]
        r, t, before, after = rigid_motion(world, observed, lens, train)
        self.assertGreater(np.median(before), 8)
        self.assertLess(np.max(after), 1.e-6)
        np.testing.assert_allclose(r, truth, atol=1.e-8)
        np.testing.assert_allclose(t, translation, atol=1.e-8)
        # Move the independent detail. It must not improve the fit.
        observed[~train, 0] += 15
        r2, t2, _, after = rigid_motion(world, observed, lens, train)
        self.assertGreater(after.min(), 14.99)
        np.testing.assert_array_equal(r, r2)
        np.testing.assert_array_equal(t, t2)
        # A moving object contributes a few training corners.
        observed[1:10:2, 0] -= 12
        r, t, _, after = rigid_motion(world, observed, lens, train)
        self.assertGreater(np.median(after), 14)
        self.assertLess(np.linalg.norm(t-translation), .003)
        self.assertLess(np.linalg.norm(r-truth), .0003)

    def test_rejects_ambiguous_fit(self):
        p = np.tile([0., 0., 12.], (28, 1))
        m = np.tile(np.eye(3), (len(p), 1, 1))
        with self.assertRaises(ValueError):
            rigid_motion(p, np.zeros((len(p), 2)), m, np.arange(len(p)) % 2 != 0)
        with self.assertRaises(ValueError):
            rigid_motion(p, np.zeros((len(p), 2)), m, np.ones(len(p), bool))


if __name__ == '__main__':
    unittest.main()
