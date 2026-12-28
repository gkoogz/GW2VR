"""Coverage and camera agreement checks for CompareAngles."""
import unittest
from collections import defaultdict, Counter
from types import SimpleNamespace

import numpy as np
from CompareAngles import across, adjacent_contrast, edge_contrast, full_samples, lookup, record, witnesses
from CompareMotion import Frame


class CompareAngles(unittest.TestCase):
    def test_witness_needs_depth_supported_majority_and_baseline(self):
        votes = np.array([[200, 155, 192, 121, -1],
                          [90,   57, 194, 122, -1],
                          [91,   63,  42, 183, -1],
                          [95,  157,  76, 124, 44]], dtype=np.int16)
        colors = np.repeat(votes[:, :, None], 3, axis=2)
        cameras = np.zeros((4, 3))
        cameras[:, 0] = [0, .1, .45, .8]
        valid, expected = witnesses(colors, cameras)
        self.assertEqual(valid.tolist(), [True, False, False, True, False])
        self.assertEqual(expected[0, 0], 92)
        # Four captures with the same camera do not show an occluded face.
        cameras[:, 0] = 0
        self.assertFalse(witnesses(colors, cameras)[0].any())

    def test_missing_result_is_reported(self):
        view = np.zeros((4, 3), dtype=np.uint8)
        other = view.copy()
        other[:, 1] = [19, 20, 45, 255]
        ok = np.ones(4, dtype=bool)
        lost = ok.copy()
        lost[-1] = False
        base = {"a": (view, ok), "b": (view, ok)}
        after = {"a": (other, ok), "b": (other, lost)}
        r = defaultdict(lambda: defaultdict(Counter))
        record(r, 'motion', ok, base, end=after)
        self.assertEqual(r['a']['motion']['absent'], 0)
        self.assertEqual(r['b']['motion']['absent'], 1)
        for tag in base:
            self.assertEqual(r[tag]['motion']['common'], 3)
            self.assertEqual(r[tag]['motion']['at_least_20'], 2)
            self.assertEqual(r[tag]['motion']['at_least_45'], 1)
            self.assertEqual(r[tag]['motion']['sum'], 84)

    def test_reprojection_requires_local_depth(self):
        e = np.zeros(21)
        e[5:8] = [10, 1, 1]
        e[13] = 1
        e[17:] = [-1, 1, -1, 1]
        z = np.full((17, 17), .5)
        colors = np.zeros((17, 17, 3), dtype=np.uint8)
        f = SimpleNamespace(e=e, z=z, nz=np.full_like(z, .08/5), before=colors, eye=colors)
        points = np.array([[0, 0, -5], [0, 0, -10], [0, 0, 1], [9, 0, -4]])
        for desktop in (True, False):
            with self.subTest(desktop=desktop):
                hit, blocked, off = lookup(f, points, desktop)[:3]
                self.assertEqual(hit.tolist(), [True, False, False, False])
                self.assertEqual(blocked.tolist(), [False, True, False, False])
                self.assertEqual(off.tolist(), [False, False, True, True])
        z[8, 9] = .3
        self.assertFalse(lookup(f, points, True)[0][0])

    def test_isolate_desktop_edge_on_visible_wall(self):
        # The monitor sees a post 3 m in front of the left half of a wall.
        # A lateral eye translation puts its image outside this eye. Both
        # endpoints of the central test segment should still see the wall.
        e = np.zeros(21)
        e[5:8] = [10, 1, 1]
        e[13] = 1
        e[14] = 2
        e[17:] = [-1, 1, -1, 1]
        z = np.full((32, 32), .5)
        z[:, :16] = .2
        plain = np.full((32, 32, 3), 48, np.uint8)
        d = np.full_like(z, .08/5)
        f = SimpleNamespace(e=e, z=z, nz=d, dw=32, dh=32, w=32, h=32,
                            eye=plain, refr=None, runs={})
        # The depth edge hits columns 9 and 10 of the eye at wall depth.
        stamped = plain.copy()
        stamped[:, :10] = 0
        f.runs = {"bad": (stamped, d), "good": (plain, d)}
        r = defaultdict(lambda: defaultdict(Counter))
        edge_contrast(r, f)
        self.assertEqual(r["bad"]["edge/silhouette"]["common"], 60)
        self.assertEqual(r["bad"]["edge/silhouette"]["at_least_45"], 60)
        self.assertEqual(r["good"]["edge/silhouette"]["at_least_20"], 0)
        self.assertEqual(r["bad"]["edge/visible"]["at_least_20"], 0)
        self.assertGreater(r["bad"]["edge/frustum"]["tested"], 0)

        # Genuine depth and paint edges are outside this test's scope.
        for image in (d, plain):
            with self.subTest(image=image.shape):
                saved = image.copy()
                image[:, :10] *= 2
                r.clear()
                edge_contrast(r, f)
                self.assertNotIn("edge/silhouette", r["bad"])
                image[:] = saved

    def test_single_pixel_gaps_on_both_axes(self):
        # A one-pixel occluder masks one row and one column of the
        # desktop only. The row sits on a strip boundary in the scanner.
        e = np.zeros(21)
        e[5:8] = [10, 1, 1]
        e[13] = 1
        e[17:] = [-1, 1, -1, 1]
        z = np.full((20, 20), .5)
        z[5, :] = z[:, 11] = .2
        plain = np.full((20, 20, 3), 110, np.uint8)
        stamped = plain.copy()
        stamped[z == .2] = 160
        d = np.full_like(z, .08/5)
        f = SimpleNamespace(e=e, z=z, nz=d, dw=20, dh=20, w=20, h=20,
                            eye=plain, refr=None, runs={"old": (stamped, d), "fixed": (plain, d)})
        r = defaultdict(lambda: defaultdict(Counter))
        key = "adjacent/silhouette"
        for rows in (1, 5, 64):
            r.clear()
            adjacent_contrast(r, f, rows)
            self.assertEqual(r["old"][key]["at_least_45"], 4*19)
            self.assertEqual(r["fixed"][key]["common"], 4*19)
            self.assertEqual(r["fixed"][key]["at_least_20"], 0)
        missing = d.copy()
        missing[5, :] = 0
        f.runs["missing"] = (plain, missing)
        r.clear()
        adjacent_contrast(r, f)
        self.assertEqual(r["missing"][key]["absent"], 2*19)
        self.assertEqual(r["old"][key]["common"], 2*19)
        f.refr = d.copy()
        f.refr[z == .2] *= 2
        r.clear()
        adjacent_contrast(r, f)
        self.assertNotIn(key, r["old"])

    def test_full_view_checks_every_interior_ray_once(self):
        f = Frame.__new__(Frame)
        f.h, f.w = 19, 17
        f.e = np.zeros(21)
        f.e[13] = 1
        f.e[17:] = [-1, 1, -1, 1]
        f.nz = np.full((f.h, f.w), .08/5)
        f.refr = f.nz.copy()
        f.refr[6, 3] *= 2
        f.nz[9, 8] = 0
        expected = {(y, x) for y in range(1, f.h-1) for x in range(1, f.w-1)
                    if (y, x) != (6, 3) and abs(y-9)+abs(x-8) > 1}
        for size in (1, 8, 64):
            pixels = [(y, x) for _, yy, xx in full_samples(f, size)
                      for y, x in zip(yy, xx)]
            self.assertEqual(len(expected), len(pixels))
            self.assertEqual(expected, set(pixels))

    def test_static_view_cannot_validate_change(self):
        f = SimpleNamespace(c=np.zeros(10))
        with self.assertRaisesRegex(ValueError, "origins"):
            across([f, f], 32)


if __name__ == "__main__":
    unittest.main()
