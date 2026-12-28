"""Controls for matched and eye-only flash areas."""
import unittest

import numpy as np

from MeasurePulses import pulse, largest, summarise, sample_triples, before_effects
from MeasureWindowMotion import extract


class CadenceTests(unittest.TestCase):
    def test_repeated_pair_masks_a_single_scene(self):
        seq = [5, 5, 6, 6, 7, 7]
        args = seq, np.arange(6)*12., np.ones(5, bool)
        levels = np.array([20, 20, 80, 80, 20, 20.])
        recorded = sample_triples(*args)
        fresh = sample_triples(*args, cadence='scenes')
        self.assertEqual(float(pulse(*levels[recorded].T).max()), 0)
        self.assertEqual(float(pulse(*levels[fresh].T).max()), 60)
        np.testing.assert_array_equal(fresh, [[0, 2, 4]])
        np.testing.assert_array_equal(sample_triples(*args, cadence='time', lag_ms=24),
                                      [[0, 2, 4], [1, 3, 5]])

    def test_no_skipping_gaps(self):
        seq = [5, 5, 6, 6, 7, 8]
        t = np.arange(6)*13.
        ok = np.array([1, 0, 1, 1, 1], bool)
        np.testing.assert_array_equal(sample_triples(seq, t, ok, cadence='scenes'), [[2, 4, 5]])
        for cadence, lag in (('time', 26), ('time', None), ('time', 2), ('time', -4),
                             ('time', 500), ('scenes', 25), ('bad', None)):
            with self.assertRaises(ValueError, msg=(cadence, lag)):
                sample_triples(seq, t, ok, cadence=cadence, lag_ms=lag)
        with self.assertRaises(ValueError):
            sample_triples([1, 1, 3, 3, 5, 5], t, np.ones(5, bool), cadence='scenes')
        with self.assertRaises(ValueError):
            sample_triples(seq, t, ok, max_ms=14, cadence='scenes')

    def test_timestamp_jitter_and_ties(self):
        seq = np.arange(6)
        t = np.array([0., 10, 18, 33, 41, 55])
        result = sample_triples(seq, t, np.ones(5, bool), cadence='time', lag_ms=20)
        np.testing.assert_array_equal(result, [[0, 2, 4], [1, 3, 5]])
        t[3] = 10
        with self.assertRaises(ValueError):
            sample_triples(seq, t, np.ones(5, bool), cadence='time', lag_ms=20)


class ComponentTests(unittest.TestCase):
    def test_faint_reversal_and_ramp(self):
        x = pulse(np.array([5., 5., 9., 3.]), np.array([7., 2., 8., 3.]),
                  np.array([6., 4., 6., 4.]))
        np.testing.assert_array_equal(x, [1, -2, 0, 0])

    def test_colour_and_gaps(self):
        image = np.array([[10, 20, -20, -20, -20],
                          [0, 10, 20, 0, -20]], 'f')
        ok = np.ones_like(image, bool)
        ok[:, 1] = False
        self.assertEqual(largest(image, ok, 8), dict(area=4, sign=-1, box=[2, 0, 3, 2]))
        self.assertIsNone(largest(image, ok, 8, size=4))
        self.assertIsNone(largest(image, ok, 20))

    def test_invalid_ray_does_not_teach_vanilla(self):
        a = np.zeros((3, 4, 6), 'f')
        a[:, :, 4] = 1
        b, c = a.copy(), a.copy()
        b[:, :, 2] = 15
        # Only part of the flash should be compared. GW2 has no samples
        # for the last column and the first pixel has no valid eye hit.
        c[:, 3, 4] = 0
        b[:, 3, 3] = 200
        ok = np.ones((3, 4), bool)
        ok[0, 0] = False
        # One raw material change, and a game ramp that is not a pulse.
        b[2, 2, 0] = 5
        b[1, 2, 3] = 5
        c[1, 2, 3] = 8
        groups = summarise([(74, None, ok, (a, b, c))])
        self.assertEqual(groups['visible']['largest']['eye']['area'], 11)
        self.assertNotIn('game_above', groups['unpaired_steady']['totals'])
        self.assertEqual(groups['paired']['totals']['game_above'], 0)
        self.assertEqual(groups['paired']['totals']['pixels'], 8)
        self.assertEqual(groups['paired_steady']['totals']['eye_over_quiet_game'], 6)
        self.assertEqual(groups['paired_steady']['totals']['quiet_game'], 6)
        self.assertEqual(groups['paired_steady']['largest']['eye_over_quiet_game']['area'], 6)
        self.assertEqual(groups['paired_steady']['largest']['eye']['pair'], 74)
        self.assertEqual(groups['visible']['per_pixel']['eye_abs'], 15)

    def test_references_share_exactly_the_same_four_taps(self):
        row = {name: np.zeros((96, 96, 4), 'u1')
               for name in ('opaque', 'lit', 'graded', 'projected', 'hits')}
        row['hits'][..., 1] = 60  # FP16 one metre
        row['hits'][..., 3] = 4 | 32
        row['hits'][10, 10, 3] = 1
        row['projected'][..., 0] = 45
        row['projected'][..., 3] = 85
        plain = extract(row, 0, 3, False)[1]
        common = extract(row, 0, 3, False, 'common')[1]
        filtered = extract(row, 0, 3, False, 'filtered')[1]
        np.testing.assert_array_equal(common[:, :, -2:], filtered[:, :, -2:])
        self.assertEqual(plain[9, 9, -2], 1)
        self.assertEqual(filtered[9, 9, -2], 0)
        self.assertEqual(filtered[8, 8, -2], 1)
        self.assertEqual(filtered[8, 8, 3], 85)
        self.assertEqual(common[8, 8, 3], 45)
        with self.assertRaises(ValueError):
            extract(row, 0, 1, False, 'unknown')

    def test_paired_stage_selection(self):
        rows = {i: dict(lit=15, graded=25, projected=155, source_opaque=48) for i in range(7)}
        del rows[2]['source_opaque']
        keys = np.arange(7)
        base, adj = before_effects(rows, keys, np.ones(6, bool))
        self.assertEqual(base[0]['projected'], 48)
        self.assertEqual(base[1]['graded'], 15)
        self.assertEqual(rows[0]['graded'], 25)
        self.assertNotIn(2, base)
        np.testing.assert_array_equal(sample_triples(keys, keys*20., adj),
                                      [[3, 4, 5], [4, 5, 6]])
        with self.assertRaises(ValueError):
            before_effects({0: {}}, np.array([0]), np.array([], bool))

    def test_empty_is_not_a_pass(self):
        with self.assertRaises(ValueError):
            summarise([])


if __name__ == '__main__':
    unittest.main()
