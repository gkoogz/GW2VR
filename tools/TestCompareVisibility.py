import unittest
from pathlib import Path
import numpy as np

from CompareVisibility import Take, compare_points, eye_front, eye_origin, witnessed


def take(x=0.):
    e = np.zeros(21)
    e[3:8] = (8, 8, 100, 1, 1)
    e[13] = 1.
    e[14] = x
    e[17:21] = (-1, 1, -1, 1)
    c = np.array([0., 0., 0., 0., 1., 0., 1., 0., 0., 0., 0.])
    t = Take.__new__(Take)
    t.path = Path("synthetic")
    t.frames = {n: (e, c, np.full((8, 8), .1)) for n in range(3)}
    t.views = {(1, 0): (e, np.full((8, 8), .008))}
    return t


class VisibilityTests(unittest.TestCase):
    def test_change_of_basis_and_incompatible_view(self):
        a = take()
        b = take(.01)
        a.verify_match(b)
        e, c, _ = b.frames[1]
        np.testing.assert_allclose(eye_origin(e, c), [.01, 0, 0])
        np.testing.assert_allclose(eye_front(e, c), [0, 0, 1])
        with self.assertRaisesRegex(ValueError, "Different seat"):
            a.verify_match(take(1.))
        e[11], e[13] = np.sin(.08), np.cos(.08)
        with self.assertRaisesRegex(ValueError, "Different seat"):
            a.verify_match(b)

    def test_missing_and_occluded(self):
        a, b = take(), take()
        depths = b.views[1, 0][1]
        depths[:, 1:3] = 0.
        depths[:, 5:7] = .016
        points = np.array([[-5., 0., -10.], [5., 0., -10.],
                           [0., 0., -10.], [25., 0., -10.]])
        _, c, _ = a.frames[1]
        inside, hidden, counts = compare_points(points, c, 1, 0, [a, b])
        self.assertEqual(inside.tolist(), [True, True, True, False])
        self.assertEqual(hidden.tolist(), [False, True, False, False])
        self.assertEqual(counts[:, inside & ~hidden].sum(1).tolist(),
                         [[0, 0, 0, 0], [1, 1, 0, 0]])

    def test_single_observation_is_insufficient(self):
        a = take()
        pts = np.array([[0., 0., -10.], [0., 0., -12.]])
        _, c, _ = a.frames[1]
        np.testing.assert_array_equal(witnessed(pts, c, a.frames, 1), pts[:1])
        a.frames[2][2][:] = 1.
        a.frames[0][2][:] = 1.
        self.assertEqual(len(witnessed(pts, c, a.frames, 1)), 0)


if __name__ == "__main__":
    unittest.main()
