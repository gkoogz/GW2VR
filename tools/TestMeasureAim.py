import unittest
try:
    import numpy as np
    from MeasureAim import measure
except ModuleNotFoundError:
    np = None


@unittest.skipIf(np is None, "NumPy is optional")
class TestMeasureAim(unittest.TestCase):
    def example(self):
        def blank(names):
            return np.zeros(50, dtype=[(key, "f8") for key in names.split()])

        raw = blank("id tick ms x y tx ty fx fy measured metres cx cy cz dx dy dz ux uy uz pinned tipX tipY w h first")
        pairs = blank("tick desk x y z")
        raw["id"] = 1+np.arange(len(raw))
        raw["tick"] = raw["ms"] = pairs["tick"] = raw["id"]*20
        raw["x"] = raw["y"] = raw["tx"] = raw["ty"] = raw["tipX"] = raw["tipY"] = .501
        raw["w"], raw["h"] = 1600, 900
        raw["fx"] = raw["fy"] = raw["dz"] = raw["uy"] = 1
        raw["cx"] = 2
        raw["pinned"] = 30
        raw["measured"] = np.maximum(0, raw["id"]-2)
        raw["first"] = 1
        raw["metres"][1::2] = 30
        raw["metres"][2::2] = 8
        return raw, pairs

    def test_foreground(self):
        raw, pairs = self.example()
        r = measure(raw, pairs, 0)
        self.assertEqual((r["submitted"], r["sampled"], r["adjacent"]), (50, 48, 47))
        self.assertEqual(r["displayed"]["step_deg"][-1], 0)
        self.assertEqual(r["direct"]["jumps_above_half_degree"], 47)

    def test_moving(self):
        raw, pairs = self.example()
        for k in ("x", "tipX", "tx"):
            raw[k] += .005*np.arange(len(raw))
        raw["cx"] = 0
        with self.assertRaisesRegex(ValueError, "mouse position"):
            measure(raw, pairs, 0)
        m = measure(raw, pairs, 0, moving=True)
        self.assertGreater(m["displayed"]["step_deg"][1], .5)
        self.assertEqual(m["displayed"]["excess_above_half_degree"], 0)
        for k in ("tipX", "tx"):
            raw[k][12] += .04
        m = measure(raw, pairs, 0, moving=True)
        self.assertEqual(m["displayed"]["excess_above_half_degree"], 2)

    def test_stopped_headset(self):
        raw, pairs = self.example()
        r = measure(raw, pairs[2:-8], 0)
        self.assertEqual((r["submitted"], r["sampled"], r["adjacent"]), (40, 40, 39))

    def test_restarts(self):
        raw, pairs = self.example()
        raw["first"][25:] = 26
        with self.assertRaisesRegex(ValueError, "restart"):
            measure(raw, pairs, 0)
        raw["measured"][25:27] = 0
        r = measure(raw, pairs, 0)
        self.assertEqual((r["restarts"], r["sampled"], r["adjacent"]), (1, 46, 44))

    def test_dropped(self):
        raw, pairs = self.example()
        raw["measured"][10] = raw["measured"][9]
        r = measure(raw, pairs, 0)
        self.assertEqual((r["sampled"], r["adjacent"]), (47, 45))

    def test_rejects_other_pixel(self):
        raw, pairs = self.example()
        raw["tipX"][5] += .001
        with self.assertRaisesRegex(ValueError, "pixel"):
            measure(raw, pairs, 0)

    def test_rejects_inconsistent_inputs(self):
        for field in ("id", "measured", "x", "dz", "tick"):
            raw, pairs = self.example()
            raw[field][10] += 500
            with self.assertRaises(ValueError, msg=field):
                measure(raw, pairs, 0)
        pairs["x"][12] = .5
        with self.assertRaisesRegex(ValueError, "seat"):
            measure(self.example()[0], pairs, 0)
