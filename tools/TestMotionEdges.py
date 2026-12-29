import tempfile
from pathlib import Path
import unittest

import numpy as np

from MotionEdges import measure, peak


class MotionEdges(unittest.TestCase):
    def test_new_cut_across_real_wall(self):
        mesh = np.zeros((14, 20), np.float32)
        mesh[5:, :3] = .1
        lit = mesh.copy()
        lit[5:, :18] = .08
        filled = np.zeros_like(mesh, np.uint32)
        filled[5:, 2:17] = 45
        self.assertEqual(peak(lit, "row", mesh, filled), ["row", 5, 18, 20, 3, 15, 14])
        self.assertEqual(peak(lit[::-1].T, "col", mesh[::-1].T, filled[::-1].T),
                         ["col", 8, 18, 20, 3, 15, 14])
        self.assertEqual(peak(mesh * 0, "row")[:4], ["row", "-", 0, 20])
        with self.assertRaises(ValueError):
            peak(lit, "row", mesh[1:], filled)

    def test_polarities_are_not_combined(self):
        d = np.zeros((3, 10), np.float32)
        d[:1, 0:4] = .01
        d[1:, 4:] = .02
        self.assertEqual(peak(d, "row")[:4], ["row", 1, 6, 10])
        self.assertEqual(peak(d * .001, "row")[2], 0)

    def test_ordered_layers(self):
        with tempfile.TemporaryDirectory() as folder:
            def path(key):
                return Path(folder) / ("depth-06-" + key + ".bin")
            zero = np.zeros((8, 16), np.float32)
            lit = zero.copy()
            lit[3:, :] = .1
            for stage, values in (("mesh", zero), ("lit", lit), ("final", lit),
                                  ("filled", (lit > 0).astype("<u4"))):
                fmt = 42 if stage == "filled" else 39
                path(stage).write_bytes(f"16 8 {fmt}\n".encode() + values.tobytes())
            rows = measure(path("mesh"))
            self.assertEqual(len(rows), 6)
            self.assertEqual(rows[4], ["final", "row", 3, 16, 16, 0, 16, 16])
            for bad in (b"16 8 39\n", b"99999 2 39\n", b"16 8 42\n" + zero.tobytes(),
                        b"16 8 39\n" + (lit * np.nan).tobytes(),
                        b"16 8 39\n" + zero.tobytes() + b"x"):
                path("lit").write_bytes(bad)
                with self.assertRaises(ValueError):
                    measure(path("mesh"))

    def test_both_source_eyes_and_optional_solid_depth(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "sight-01-01.bin"
            pose = b"0 0 0 0 0 0 1 -1 1 -1 1\n"
            x = np.zeros((5, 10), "<f2")
            x[2:] = .1
            raw = (b"GW2STEREO 1 91 6.000000\n" +
                   b"10 5 1\n" + pose * 2 + bytes(200) + x.tobytes() + bytes(100) +
                   b"10 5 0\n" + pose * 2 + bytes(200) + x[::-1].tobytes() + b"END")
            path.write_bytes(raw)
            rows = measure(path)
            self.assertEqual(rows[0][:5], ["left", "row", 2, 10, 10])
            self.assertEqual(rows[2][:5], ["right", "row", 2, 10, 10])
            for bad in (raw[1:], raw + b"x", raw[:-1], raw.replace(pose, b"nan " + pose[2:])):
                path.write_bytes(bad)
                with self.assertRaises(ValueError):
                    measure(path)


if __name__ == "__main__":
    unittest.main()
