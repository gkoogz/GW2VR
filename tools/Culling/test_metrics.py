"""Small offline numerical checks. Run with python -B work/deep/metrics/test_metrics.py."""

import math
import unittest

import numpy as np

import CompareRearWitnesses as common
import MeasureLightReach as light
import MeasureRegisteredRear as rear


class StereoTests(unittest.TestCase):
    def test_sloped_plane(self):
        # Inverse depth on a planar triangle is linear. For left samples
        # a + g*x and x_R = x_L - f*B*depth/.08, solve for right depth.
        row = .0025 + 2e-6 * np.arange(rear.W)
        left = np.broadcast_to(row, (rear.H, rear.W))
        right = np.broadcast_to(row / (1 - 2e-6 * rear.FX * .064 / .08), left.shape)
        stats = rear.stereo_check(left, right)
        self.assertEqual(stats["baseline_mm_p25_p50_p75"], [64., 64., 64.])
        for a, b in [(right, left), (left, left), (left, np.zeros_like(right))]:
            with self.assertRaises(ValueError):
                rear.stereo_check(a, b)

    def test_projection(self):
        # Quarter-turn swaps forward and right. The same object starts
        # at X=50 in the left frame, X=49.936 in the right. After the
        # rotation the right eye sees it a further 64 mm to the left.
        rad = math.radians(9)
        for eye, baseline in [("L", 0.), ("R", .064)]:
            src, dst, z = rear.project(np.array([[50.-baseline, 0., 5.]]), eye, math.pi/2, np.zeros(3))
            self.assertEqual(src.tolist(), [0])
            expected_z = 50. * math.cos(rad)
            expected_x = math.floor(rear.W/2 - (5. + baseline) * rear.FX / expected_z)
            expected_y = math.floor(rear.H/2 - rear.FY * math.tan(rad))
            self.assertAlmostEqual(z.item(), expected_z)
            self.assertEqual(dst.item(), expected_y * rear.W + expected_x)

    def test_visibility_and_neighbourhood(self):
        # Two samples project to the same pixel. The closer one must win.
        p = np.array([[0., 0., 110.], [0., 0., 55.]])
        src, dst, z = rear.project(p, "L", 0., np.zeros(3))
        self.assertEqual(src.tolist(), [1])
        raw = np.zeros((rear.H, rear.W), dtype="<f4")
        for depth, category in [(0, 3), (.08/110, 2), (.08/25, 1), (.08/z.item(), 0)]:
            raw.flat[dst.item()+1] = depth
            labels = rear.classify(raw, dst, z)
            self.assertEqual([i for i, values in enumerate(labels) if values[0]], [category])

    def test_invalid_camera(self):
        lines = ["Walk sample 126 | anchored 1 | yaw nan | travel m 38 | sequence 10 | primary age ms 73",
                 "Walk files 126 | complete"]
        with self.assertRaises(ValueError):
            rear.metadata(lines, 126)

    def test_common_samples_across_different_views(self):
        right = rear.W * rear.H
        a = np.array([[3, 1, 1, 0, 0], [right+3, 0, 0, 0, 1], [4, 1, 1, 0, 0]])
        b = np.array([[right+3, 1, 0, 0, 0], [4, 0, 0, 1, 0], [right+4, 1, 1, 0, 0]])
        r = common.compare(a, b)
        self.assertEqual((r["samples"], r["left_samples"]), (2, 1))
        self.assertEqual(r["missing_to_match"], 1)
        self.assertEqual(r["match_to_missing"], 0)
        self.assertEqual(r["a_pct"]["tight_center"], 50.)
        self.assertEqual(r["b_pct"]["tight_center"], 0.)
        self.assertEqual(common.compare(a[:1], b)["samples"], 0)


class LightTests(unittest.TestCase):
    def test_head_centre_yaw_and_travel(self):
        # The stop is 39 m forward from the start. The same stationary
        # object lies 39 m farther behind at the stop in level rear axes.
        c, s = math.cos(math.pi/6), .5
        x, y, z = 6., 2., 150. + 39.
        for eye, offset in [("L", .032), ("R", -.032)]:
            p = np.array([[x*c + z*s + offset, y, z*c - x*s]])
            fit = (0., np.zeros(3), {"yaw_deg": 210., "travel_m": 39.})
            result = light.at_start(p, eye, fit)
            np.testing.assert_allclose(result, [[6., 2., 150.]], atol=1e-10)

    def test_light_planes(self):
        line = "Shadow bounds | source 1 | tile 2 | X .01 0 0 0 | Y 0 .02 0 0 | Z 0 0 .005 0"
        tile = light.bounds([line], 1)[2]
        p = np.array([[0., 0., 0.], [10., 10., 50.], [0., 0., 215.], [0., 0., -15.]])
        np.testing.assert_allclose(light.tile_distance(p, tile)[0], [0., -40., 15., 15.])
        for lines in [[], [line.replace("Z 0", "Q 0")], [line, line.replace(".01", ".02")]]:
            with self.assertRaises(ValueError):
                light.bounds(lines, 1)

    def test_guard_and_overlapping_tiles(self):
        tile = np.diag([.01, .01, .01, 1.])[:3]
        p = np.array([[0., 0., 50.], [100.3, 0., 50.], [110., 0., 50.]])
        rows = np.column_stack((p, p, [False, True, True]))
        r = light.describe(rows, {1: tile, 2: tile}, .5)
        self.assertEqual(r["samples"], 3)
        self.assertEqual(r["inside_pct"], 33.333)
        self.assertEqual(r["outside_both_with_guard_pct"], 33.333)
        self.assertEqual(r["uncertain_pct"], 33.333)
        self.assertEqual(r["missing_inside_pct"], 0.)


if __name__ == "__main__":
    unittest.main()
