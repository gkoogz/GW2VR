"""Synthetic checks for CameraControl. No recordings or game needed."""

import math
import unittest

import numpy as np

from CameraControl import angle, footprint, orbit_floor, orient, pinhole, solid_angle, unit


class CameraTests(unittest.TestCase):
    def test_orbit_limit(self):
        # Five metres behind the character. Unlimited boom and height can
        # remove longitudinal and vertical errors until the character is behind.
        t = np.deg2rad([0, 30, 90, 120, 180])
        direction = np.column_stack([-np.sin(t), np.zeros_like(t), np.cos(t)])
        gap = orbit_floor(np.array([0, 3, -5]), direction, 0)
        np.testing.assert_allclose(gap, [0, 2.5, 5, 5, 5], atol=1e-9)
        self.assertAlmostEqual(orbit_floor(np.array([.11, 9, -5]), np.array([0, .8, .6]), .08), .03)
        with self.assertRaises(ValueError):
            orbit_floor(np.zeros(3), np.array([0, 1, 0]), 0)

    def test_axes(self):
        a = math.sqrt(.5)
        q = np.array([[a, 0, 0, a], [0, a, 0, a], [0, 0, a, a]])
        frame = orient(q)
        np.testing.assert_allclose(frame[:, :, 2], [[0, 1, 0], [-1, 0, 0], [0, 0, 1]], atol=1e-8)
        np.testing.assert_allclose(frame[2, :, 0], [0, 1, 0], atol=1e-8)
        np.testing.assert_allclose(frame, orient(-q))
        np.testing.assert_allclose(np.linalg.det(frame), [1, 1, 1])
        self.assertAlmostEqual(angle(frame[0, :, 2], frame[1, :, 2]), 90.)
        with self.assertRaises(ValueError):
            orient(np.zeros(4))

    def test_off_axis(self):
        camera = pinhole(np.array([2., 1., 0.]), np.eye(3), [-2, 1, -1, 3])
        for point, result in (([-2, -1, 2, 1], [-2, -2, 2]),
                              ([4, 7, 2, 1], [2, 2, 2]),
                              ([1, 3, 2, 1], [0, 0, 2])):
            np.testing.assert_allclose(camera @ point, result, atol=1e-9)

    def test_fraction(self):
        lens = [-1., 1., -1., 1.]
        offset = np.array([1., 0., 0.])
        self.assertAlmostEqual(footprint(lens, [1, 1], np.eye(3), offset, 0), 1.)
        self.assertAlmostEqual(footprint(lens, [1, 1], np.eye(3), offset, 1), .5)
        self.assertAlmostEqual(footprint(lens, [1, 1], np.eye(3), offset, .5), 0.)
        self.assertAlmostEqual(footprint(lens, [.5, .5], np.eye(3), offset, 0), .25)
        back = orient(np.array([0, 1, 0, 0]))
        self.assertAlmostEqual(footprint(lens, [1, 1], back, offset, 0), 0.)
        self.assertAlmostEqual(solid_angle(*lens), 4*math.pi/6)

    def test_oblique(self):
        # Compare exact clipping with independent brute-force points, including
        # rotations past the camera, near objects, roll and an asymmetric lens.
        lens, game = (-1.7, 1.2, -1.74, 1.16), (1.24, .70)
        q = np.random.default_rng(62)
        cases = 19
        frames = orient(unit(q.normal(size=(cases, 4))))
        shifts = q.normal(size=(cases, 3))*4
        grid = (np.arange(256)+.5)/256
        x, y = np.meshgrid(lens[0]+grid*(lens[1]-lens[0]), lens[2]+grid*(lens[3]-lens[2]))
        rays = np.stack([x, y, np.ones_like(y)]).reshape(3, -1)
        for depth in (0, 4, 40):
            scores = footprint(lens, game, frames, shifts, depth)
            for R, T, exact in zip(frames, shifts, scores):
                px, py, z = R @ rays + (T[:, None]/depth if depth else 0)
                on_screen = (z > 0) & (abs(px) <= z*game[0]) & (abs(py) <= z*game[1])
                self.assertAlmostEqual(exact, float(np.mean(on_screen)), delta=.0015)


if __name__ == "__main__":
    unittest.main()
