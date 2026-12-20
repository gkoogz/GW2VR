import unittest
import numpy as np
from MeasureStability import observe, stages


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

    def test_skipped_timing_markers(self):
        data = np.full((3, 20), -1., dtype=float)
        data[:, 12:14] = [[3, 7], [-1, 1], [6, 4]]
        result = stages(data)
        self.assertEqual(set(result), {'acquire_resources'})
        self.assertEqual(result['acquire_resources']['ms'], [4., 4., 4.])


if __name__ == '__main__':
    unittest.main()
