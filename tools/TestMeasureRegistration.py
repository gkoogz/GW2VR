import unittest

import numpy as np

from MeasureRegistration import View, diagnose, tiles, corners, track


class RegistrationTests(unittest.TestCase):
    @staticmethod
    def view(x, yaw=0., pitch=0.):
        row = np.zeros(21)
        row[13] = 1.
        row[14:17] = x, -.25, -7.
        row[17:21] = -1.20, 1.04, -1.23, 1.01
        scene = dict(camX=0., camY=4., camZ=-12., avatarX=0., avatarY=0., avatarZ=0.)
        return View(row, dict(cy=yaw, cp=pitch), scene, (1024, 1024))

    def test_orbit_predicts_two_eyes_and_rejects_outliers(self):
        src = self.view(-.032)
        eyes = [self.view(x, .14, -.04) for x in (-.032, .032)]
        grid = np.arange(150, 900, 40)
        points = np.array(np.meshgrid(grid, grid)).reshape(2, -1).T
        depth = np.linspace(2, 30, len(points))
        position = src.points(points, depth)
        known = np.array([-.01467, -.00802])
        matches = []
        for eye in eyes:
            obs, _ = eye.project(position, known)
            sample = np.c_[points, depth, obs, np.ones(len(points))]
            sample[::15, 3:5] += 20.
            matches.append(sample)
        report = diagnose(src, eyes, *matches)
        self.assertTrue(np.allclose(report["orbit_correction_degrees"], np.degrees(known), atol=.005))
        for name in ("left", "right"):
            self.assertGreater(report[name]["reported"]["median_px"], 2.)
            self.assertLess(report[name]["fitted"]["median_px"], .08)
        # Perturb every right-eye match. The left-only fit must stay fixed.
        matches[1][:, 3] += 12.
        check = diagnose(src, eyes, *matches)
        self.assertEqual(check["orbit_correction_degrees"], report["orbit_correction_degrees"])
        self.assertGreater(check["right"]["fitted"]["median_px"], 11)
        with self.assertRaises(ValueError):
            diagnose(src, eyes, matches[0][tiles(matches[0])], matches[1])

    def test_asymmetric_lens_and_match(self):
        eye = self.view(-.032)
        rng = np.random.default_rng(45)
        image = rng.uniform(0, 255, (384, 384)).astype(np.float32)
        z = np.full(image.shape, 5.)
        xy = corners(image, z, 13, True)
        depths = z[xy[:, 1], xy[:, 0]]
        xy2, depths2 = eye.project(eye.points(xy, depths))
        self.assertTrue(np.allclose(xy, xy2) and np.allclose(depths, depths2))
        shifted = np.roll(image, (4, -6), (0, 1))
        matches = track(eye, eye, image, shifted, xy, depths)
        self.assertGreater(len(matches), 60)
        offset = np.median(matches[:, 3:5] - matches[:, :2], axis=0)
        self.assertTrue(np.allclose(offset, [-6, 4], atol=.05))
        self.assertFalse(len(corners(image, np.zeros_like(z), 13)))
        self.assertFalse(len(corners(np.zeros_like(image), z, 13)))

    def test_degenerate_camera(self):
        with self.assertRaises(ValueError):
            self.view(0, 0., np.pi / 2)


if __name__ == "__main__":
    unittest.main()
