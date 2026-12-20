from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import numpy as np

from CompareLight import classify, study, summary


class LightTest(unittest.TestCase):
    def test_geometry_and_depth_before_colour(self):
        p = np.tile([0., -1., -25.], (5, 1))
        n = np.tile([0., 1., 0.], (5, 1))
        q = p + [1., 0., 0.]
        q[3, 1] = -1.25
        good = np.ones(5, dtype=bool)
        incidence = np.array([.04, .04, .35, .04, .04])
        a = (p, n, good, incidence, np.array([.25, .25, 1., .25, .25]))
        b = (q, n, np.array([1, 1, 1, 1, 0], dtype=bool), incidence,
             np.array([.6, 1.4, 1., .6, .6]))
        c = classify(a, b)
        self.assertEqual(np.flatnonzero(c["grazing_hidden"]).tolist(), [0])
        self.assertEqual(np.flatnonzero(c["order_change"]).tolist(), [1])
        self.assertEqual(np.flatnonzero(c["resolved_direct"]).tolist(), [2])
        self.assertEqual(summary([]), {"pairs": 0})

    def test_replayed_wall_identical_to_live(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            replay = root/"test"
            replay.mkdir()
            eye = [5, 0, 1, 64, 64, 100, 1, 1, 1, -.08, 0, 0, 0, 1, 0, 0, 0, -1, 1, -1, 1]
            (root/"eyes.tsv").write_text(" ".join(map(str, eye)))
            for name, value in [("native-depth", .008), ("depth", .1)]:
                np.full((64, 64), value, dtype="<f4").tofile(root/f"05-0-{name}.f32")
            ppm = b"P6\n64 64\n255\n"+bytes([30, 80, 65])*4096
            (root/"05-0-native.ppm").write_bytes(ppm)
            (root/"05-0-recovered.ppm").write_bytes(ppm)
            path = replay/"05-0-recheck-test.ppm"
            path.write_bytes(ppm)
            result = study(root, 5, [replay], columns=48)["measurements"]
            self.assertEqual(result["live"], result["test"])
            direct = result["live"]["resolved_direct"]
            self.assertGreater(direct["pairs"], 2000)
            self.assertEqual(direct["p95_stops"], 0)
            path.write_bytes(b"P6\n40 40\n255\n"+bytes(40*40*3))
            with self.assertRaises(ValueError):
                study(root, 5, [replay], columns=48)
