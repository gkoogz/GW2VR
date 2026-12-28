"""Receiver and control selection are independent of the replay under test."""
from pathlib import Path
import unittest
from unittest.mock import patch

import numpy as np

from StudyExposure import matching_colours
from StudyHalo import change, choose, compare, expand, score


class Halo(unittest.TestCase):
    def setUp(self):
        self.depth = np.full((35, 41), .2, dtype=np.float32)
        self.meta = (0, 0, 0, 0, 0, 1., -.08, .5)
        self.pre = np.full((*self.depth.shape, 3), 70, dtype=np.uint8)
        self.post = self.pre.copy()
        self.world = self.pre+5
        self.coverage = np.ones_like(self.depth)
        self.coverage[9:14, 12:17] = .5*(1-.08/3)
        self.accepted = self.coverage.copy()
        self.post[11, 14] = [70, 74, 110]
        self.world[9:14, 12:17] = 96

    def samples(self, region=None):
        return choose(self.pre, self.post, self.world, self.depth, 100,
                      self.coverage, self.accepted, self.meta, region)

    def test_disjoint_controls(self):
        n, ids, expected = self.samples()
        self.assertEqual((n, len(ids)), (8, 8))
        self.assertTrue((expected == 75).all())
        curve = np.zeros((7, 3), dtype=np.float32)
        self.assertEqual(score(self.world, curve, ids, expected)['above16'], 8)
        self.assertEqual(score(self.pre+5, curve, ids, expected)['above8'], 0)
        self.assertEqual(score(self.pre-4, curve, ids, expected)['darker8'], 8)
        # A crop does not restrict the pool of independent controls.
        self.assertEqual(self.samples((13, 10, 14, 13))[0], 3)
        with self.assertRaises(ValueError):
            self.samples((0, 1, 999, 4))
        with self.assertRaises(ValueError):
            mask = self.depth > 0
            matching_colours(self.pre, self.world, mask, mask)

    def test_no_replayed_foreground(self):
        self.accepted[11, 14] = 1
        self.assertEqual(self.samples()[0], 0)

    def test_score_both_directions_and_protect_core(self):
        _, ids, expected = self.samples()
        curve = np.zeros((7, 3), dtype=np.float32)
        base = self.world.copy()
        new = base.copy()
        new.reshape(-1, 3)[ids[0]] = 75
        new.reshape(-1, 3)[ids[1]] = 42
        new[11, 14] = 116
        cores = np.any(self.pre != self.post, axis=2)
        result = change((base, curve), (new, curve), cores, ids, expected)
        self.assertEqual(result, dict(same_curve=True, changed=3, brighter=1,
                                      changed_at_core=1, worse=1, worse4=1, better8=1))
        # Without suitable controls the foreground guard must still run.
        result = change((base, curve), (new, curve), cores, ids[:0], expected[:0])
        self.assertEqual(result['changed_at_core'], 1)
        self.assertNotIn('worse', result)

    def test_behind_ground_or_dark(self):
        self.depth[11, 14] = .025
        self.assertEqual(self.samples()[0], 0)
        self.depth[11, 14] = .2
        self.post[11, 14] = 10
        self.assertEqual(self.samples()[0], 0)

    def test_replay_uses_first_output_as_reference(self):
        root = Path('take')
        eye = np.array([0, 0, 0, 41, 35, 100])
        with patch('StudyHalo.row', side_effect=[eye, self.meta]), \
                patch('StudyHalo.flat', side_effect=[self.depth, self.coverage, self.accepted]), \
                patch('StudyHalo.image', side_effect=[self.pre, self.post, self.world,
                                                       self.world, self.pre+5, self.world]), \
                patch('StudyHalo.np.fromfile', return_value=np.zeros(28, 'f')):
            result = compare(root, 0, [(root, tag) for tag in ['a', 'b', 'c']])
        self.assertEqual(result['baseline'], 'a')
        self.assertEqual(result['changes']['b']['better8'], 8)
        self.assertEqual(result['changes']['c']['changed'], 0)
        self.assertEqual(result['matched'], 8)

    def test_unsupported(self):
        self.pre[10, 13] = self.post[10, 13] = 45
        self.assertEqual(len(self.samples()[1]), 7)
        self.depth[:] = 1
        self.assertEqual(self.samples()[0], 0)

    def test_support_clipped(self):
        m = np.zeros((4, 4), dtype=bool)
        m[0, 0] = True
        self.assertEqual(expand(m, 1).sum(), 4)
        self.assertTrue((expand(m, 0) == m).all())
        self.assertTrue(expand(m, 10).all())
        with self.assertRaises(ValueError):
            expand(m, -1)


if __name__ == '__main__':
    unittest.main()
