import hashlib
import math
import unittest

import numpy as np

from BenchDepthCamera import compare, yaw_map, poses_from


def fixture(yaw=.5, scale=2., stereo=1., pitch=-.1):
    # Construct both observations independently via matrix multiplication.
    s, c = math.sin(yaw), math.cos(yaw)
    u, v = math.sin(pitch), math.cos(pitch)
    pitched = np.array([[1., 0., 0.], [0., v, u], [0., -u, v]])
    eyes = np.array([[c, 0., s], [0., 1., 0.], [-s, 0., c]]) @ pitched
    neck = np.array([.086*s, 0., .086*(c-1)]) @ pitched
    return [np.column_stack([eyes, (neck + side*stereo*eyes[0])/scale])
            for side in (-.03201989, .03201989)]


class NativeCamera(unittest.TestCase):
    def test_real_displacement(self):
        for yaw in (-.628, 0, .628):
            for scale in (.5, 1., 2.):
                for stereo in (1., 1.18):
                    a, b = fixture(yaw, scale, stereo, .45)
                    row = compare(a, b, yaw, scale, stereo)
                    for key in ("errorMm", "baselineErrorMm", "leftMm", "rightMm", "axisError"):
                        self.assertEqual(row[key], 0.)
                    if yaw:
                        self.assertGreater(row["midpointMm"], 10)

    def test_detached_camera_and_wrong_eyes(self):
        a, b = fixture()
        a[0, 3] += 11.
        b[0, 3] += 11.
        self.assertAlmostEqual(compare(a, b, .5, 2., 1.)["errorMm"], 11000)
        a, b = fixture()
        self.assertGreater(compare(b, a, .5, 2., 1.)["baselineErrorMm"], 60.)
        self.assertGreater(compare(a, b, -.5, 2., 1.)["axisError"], .9)
        a[0, 3] = np.nan
        with self.assertRaises(ValueError):
            compare(a, b, .5, 2., 1.)

    def test_integrity(self):
        raw = b"s srGlance srHeadYaw tdEyes\n0 1 0 0\n1 1 0 3\n2 1 .1 3\n"
        receipt = dict(visualOnly=dict(file="pace-01.tsv", sha256=hashlib.sha256(raw).hexdigest()))
        self.assertEqual(poses_from(raw, receipt), {1.: .1})
        with self.assertRaisesRegex(ValueError, "receipt mismatch"):
            poses_from(raw.replace(b".1", b".3"), receipt)

    def test_display_pose_after_header(self):
        keys = "s srGlance srHeadYaw tdEyes"
        self.assertEqual(yaw_map(iter([keys, "0 1 0 0", "1 1 0 3", "2 1 .2 3", "3 1 .3 2"])),
                         {1.: .2})
        with self.assertRaises(ValueError):
            yaw_map(iter([keys, "1 1 0 3", "1 1 .2 3"]))


if __name__ == "__main__":
    unittest.main()
