import unittest

try:
    import numpy as np
except ModuleNotFoundError:
    np = None

if np is not None:
    from MeasureOrbit import measure
    from StudyCamera import tick_response


@unittest.skipIf(np is None, "NumPy is optional")
class TestCameraReplay(unittest.TestCase):
    def test_repeat_gap_and_reset(self):
        ticks = np.array([12, 13, 13, 15, 16, 1, 2])
        seconds = np.array([0., .01, .015, .05, .07, 1., 1.03])
        reset = np.array([1, 0, 0, 0, 0, 1, 0])
        # Repeating a tick cannot consume travel. Two steps of 20 ms
        # advance successively by 30% then 40% with a two-tick window.
        np.testing.assert_allclose(tick_response(ticks, seconds, reset, 2),
                                   [1., .2, 0., 1. - .7 * .6, .4, 1., .6])
        for last in [1.5, 0, 8]:
            bad = ticks.astype(float)
            bad[-1] = last
            with self.assertRaises(ValueError):
                tick_response(bad, seconds, reset)
        with self.assertRaises(ValueError):
            tick_response(ticks, seconds[::-1], reset)

    def sample(self):
        def rows(names):
            return np.zeros(6, dtype=[(key, "f8") for key in ("tick seq " + names).split()])
        pairs = rows("ms yaw pitch desk sy cy sceneAge x y z")
        views = rows("avatarX avatarY avatarZ")
        orbit = rows("applied nativeX nativeY nativeZ reach rise side")
        for table in (pairs, views, orbit):
            table["tick"] = np.arange(len(table))
            table["seq"] = table["tick"] // 3
        pairs["ms"] = np.arange(6) * 12.5
        pairs["yaw"] = np.pi / 4
        pairs["desk"] = np.pi / 4
        pairs["sy"] = -3 * np.pi / 2
        pairs["cy"] = np.pi / 2
        views["avatarX"], views["avatarY"], views["avatarZ"] = 100, 20, 30
        orbit["applied"], orbit["reach"], orbit["rise"], orbit["side"] = 1, 10, 2, .3
        orbit["nativeX"], orbit["nativeY"], orbit["nativeZ"] = 110, 22, 30
        pairs["x"], pairs["y"], pairs["z"] = 110, 22, 30.3
        return pairs, views, orbit

    def test_independent_control_and_shoulder(self):
        pairs, views, orbit = self.sample()
        model, values, used, checked, adjacent = measure(pairs, views, orbit)
        self.assertEqual((model, used, checked, adjacent), ("full", 6, 6, 5))
        np.testing.assert_allclose(values["placed pivot error m"], 0, atol=1e-6)
        np.testing.assert_allclose(values["native pivot error m"], .3)
        np.testing.assert_allclose(values["source yaw deg"], 0, atol=1e-6)
        pairs["pitch"] = np.pi / 6
        pairs["x"], pairs["y"] = 100 + np.sqrt(96), 20
        np.testing.assert_allclose(measure(pairs, views, orbit)[1]["placed pivot error m"], 0, atol=1e-6)

    def test_reject_mismatch_and_do_not_join_gaps(self):
        pairs, views, orbit = self.sample()
        orbit["applied"][2] = 0
        pairs["x"][2] = 500
        pairs["ms"][-1] += 200
        pairs["pitch"][-1] = np.pi / 2
        _, values, used, checked, adjacent = measure(pairs, views, orbit)
        self.assertEqual((used, checked, adjacent), (5, 4, 2))
        np.testing.assert_allclose(values["placed step m"], 0)
        views["tick"][2] += 1
        with self.assertRaises(ValueError):
            measure(pairs, views, orbit)
        with self.assertRaises(ValueError):
            measure(pairs, views[:-1], orbit)
