import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from StudyEyeSharing import Eye, compare, read_pair


def flat(x=0.):
    z = np.full((8, 8), .08)
    pose = np.array([x, 0., 0., 0., 0., 0., 1., -1., 1., -1., 1.])
    rgb = np.arange(192, dtype=np.uint8).reshape(8, 8, 3)
    return Eye(pose, rgb, z, z.copy())


class EyeSharingTest(unittest.TestCase):
    def test_same_eye(self):
        a = flat()
        a.pose[3:7] = [0., 2**-.5, 0., 2**-.5]
        counts = compare(a, a, 1)
        for k in ("points", "hits", "inside", "aligned", "supported"):
            self.assertEqual(counts[k], 36)
        self.assertEqual(counts["over0"], 0)

    def test_parallel_shift(self):
        a, b = flat(), flat(.25)
        b.rgb[:, :-1] = a.rgb[:, 1:]
        found = compare(a, b, 1)
        self.assertEqual(found["supported"], 36)
        self.assertEqual(found["over0"], 0)
        b.pose[0] = .125
        found = compare(a, b, 1)
        self.assertEqual(found["quarter"], 0)
        self.assertGreater(found["over0"], 0)

    def test_asymmetric_lens(self):
        a, b = flat(), flat()
        b.pose[7:9] += .25
        b.rgb[:, :-1] = a.rgb[:, 1:]
        self.assertEqual(compare(a, b, 1)["over0"], 0)

    def test_changed_illumination(self):
        a, b = flat(), flat()
        b.rgb[:, :, 0] += 21
        result = compare(a, b, 1)
        self.assertEqual(result["over20"], 36)

    def test_occlusion_sky_and_transparency(self):
        a, b = flat(), flat()
        b.depth[:] = b.solid[:] = .16
        self.assertEqual(compare(a, b, 1)["supported"], 0)
        b.depth[:] = .08
        self.assertEqual(compare(a, b, 1)["supported"], 0)
        a.depth[:] = 0
        self.assertEqual(compare(a, b, 1)["hits"], 0)

    def test_input(self):
        with TemporaryDirectory() as root:
            path = Path(root) / "sight-01-01.bin"
            header = b"GW2STEREO 1 91 1.0\n"
            pose = b"0 0 0 0 0 0 1 -1 1 -1 1\n"
            eye = b"4 4 1\n" + 2*pose + bytes(16*8)
            path.write_bytes(header + 2*eye + b"END")
            self.assertEqual(read_pair(path)[0].rgb.shape, (4, 4, 3))
            path.write_bytes(header + eye)
            with self.assertRaises(ValueError):
                read_pair(path)
            (path.parent / "reference-01").touch()
            with self.assertRaisesRegex(ValueError, "reference"):
                read_pair(path)


if __name__ == "__main__":
    unittest.main()
