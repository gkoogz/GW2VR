import unittest
import numpy as np
from MeasureStability import basis, capture_basis, observe, stages, pan_target, pan_motion


def fixture():
    pair = np.zeros(4, [(k, float) for k in 'ms tick seq desk cy cp yaw pitch x y z'.split()])
    names = 'tick seq avatarX avatarY avatarZ camX camY camZ'.split()
    names.extend(side + k for side in 'lr' for k in 'XYZWxyz')
    views = np.zeros(4, [(k, float) for k in names])
    pair['ms'] = [0, 12, 24, 53]
    pair['tick'] = views['tick'] = [1000, 1012, 1024, 1053]
    pair['seq'] = views['seq'] = [1, 1, 1, 2]
    # Both camera and character move one metre. A 90-degree desk turn
    # moves the camera around the player without changing the seat.
    pair['desk'][2:] = pair['cy'][2:] = np.pi/2
    views['avatarX'] = [0, 1, 1, 1]
    pair['x'] = views['camX'] = [0, 1, 4, 4]
    pair['z'] = views['camZ'] = [-3, -3, 0, 0]
    views['lW'] = -1
    views['rW'] = 1
    views['lx'], views['rx'] = -.032, .032
    return pair, views


class Stability(unittest.TestCase):
    def test_camera_roll_is_separate_from_head_motion(self):
        p, level = fixture()
        p['cp'] = [-.19, .1, .05, -.12]
        frames = basis(p['cy'], p['cp'])
        np.testing.assert_array_equal(capture_basis(p, level), frames)
        bank = np.zeros(len(p), [('cUp'+k, float) for k in 'XYZ'])
        roll = np.array([.01, -.003, .006, -.014])[:, None]
        up = frames[:, 1]*np.cos(roll) - frames[:, 0]*np.sin(roll)
        right = frames[:, 0]*np.cos(roll) + frames[:, 1]*np.sin(roll)
        for i, k in enumerate('XYZ'):
            bank['cUp'+k] = up[:, i]
        np.testing.assert_allclose(capture_basis(p, bank),
                                   np.stack((right, up, frames[:, 2]), axis=1), atol=1e-10)
        bank['cUpY'][1] = np.nan
        with self.assertRaises(ValueError):
            capture_basis(p, bank)

    def test_motion_removed_before_scoring(self):
        p, v = fixture()
        out = observe(p, v)
        for k in ('seat_peak_mm', 'eye_center_peak_mm', 'gaze_peak_degrees', 'separation_span_mm'):
            self.assertAlmostEqual(out[k], 0, msg=k)
        self.assertEqual((out['scenes'], out['over_twice'], out['change_over_twice']), (2, 1, 1))
        self.assertEqual(observe(p, v, 60)['over_twice'], 0)

    def test_independent_stages(self):
        p, v = fixture()
        v['ly'][1] += .006
        v['lY'][2], v['lW'][2] = np.sin(.1), np.cos(.1)
        p['x'][3] += .002
        out = observe(p, v)
        self.assertAlmostEqual(out['eye_center_peak_mm'], 3.)
        self.assertAlmostEqual(out['gaze_peak_degrees'], np.degrees(.2))
        self.assertAlmostEqual(out['seat_peak_mm'], 2.)

    def test_reject_bad_clock_or_pose(self):
        for component, key, value in [(1, 'seq', 344), (1, 'tick', 4), (1, 'lW', 0),
                                       (0, 'ms', 0), (0, 'desk', np.nan), (0, 'pitch', np.nan)]:
            data = fixture()
            data[component][key][1] = value
            with self.assertRaises(ValueError):
                observe(*data)

    def test_pan_uses_a_continuous_heading(self):
        names = 'ms desk yaw pitch sy sp cy cp sceneAge'.split()
        p = np.zeros(1040, [(k, float) for k in names])
        p['ms'] = np.arange(len(p))*12.5
        t = p['ms']*.001
        p['desk'] = (np.radians(pan_target(t))+2*np.pi) % (2*np.pi)-np.pi
        p['yaw'] = .5*np.sin(8*t)
        p['cy'] = p['sy'] = p['desk']+p['yaw']
        metrics = pan_motion(p)
        self.assertLess(metrics['target_p95_deg'], 1e-6)
        self.assertLess(metrics['scene_axis_p95_deg'], 1e-5)
        self.assertLess(metrics['speed_p95_dps'], 120)
        self.assertAlmostEqual(metrics['peak_interval_ms'], 12.5)
        p['cy'] += .2
        p['desk'][1::2] = p['desk'][::2]
        metrics = pan_motion(p)
        self.assertGreater(metrics['still_percent'], 49.)
        self.assertGreater(metrics['scene_axis_p95_deg'], 10.)
        with self.assertRaises(ValueError):
            pan_motion(p[:720])
        p['desk'] = 0
        with self.assertRaises(ValueError):
            pan_motion(p)

    def test_skipped_timing_markers(self):
        data = np.full((3, 20), -1., dtype=float)
        data[:, 12:14] = [[3, 7], [-1, 1], [6, 4]]
        result = stages(data)
        self.assertEqual(set(result), {'acquire_resources'})
        self.assertEqual(result['acquire_resources']['ms'], [4., 4., 4.])


if __name__ == '__main__':
    unittest.main()
