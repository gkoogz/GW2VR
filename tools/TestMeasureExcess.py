"""Visibility and motion controls for the matched stereo trace readers."""
import unittest
from unittest.mock import Mock

import numpy as np

import MeasureExcess as excess
import MeasureWindowMotion as windows


def observation(width=1, height=1, z=15, count=16):
    hits = np.zeros((height, width, 4), dtype='u1')
    hits[..., :2] = np.array([z], dtype='<f2').view('u1')
    hits[..., 3] = count
    return dict(hits=hits, **{n: np.full_like(hits, 24) for n in
                             ('opaque', 'lit', 'graded', 'projected')})


class MeasuredExcess(unittest.TestCase):
    def test_depth_and_confidence(self):
        hits = observation(3)['hits']
        hits[0, 1, 2] = 21
        hits[0, 2, 3] = 7 | 128
        z, valid, full, edge = excess.decode(hits)
        self.assertTrue((z == 15).all())
        self.assertEqual(valid.tolist(), [[True, False, True]])
        self.assertEqual(full.tolist(), [[True, True, False]])
        self.assertEqual(edge.tolist(), [[0, 0, 4]])
        for image in (hits[..., 1:], hits.astype('f'), observation(z=np.nan)['hits'],
                      observation(z=-2)['hits'], observation(count=17)['hits']):
            with self.assertRaises(ValueError):
                excess.decode(image)

    def test_keep_shared_vanilla_animation(self):
        rows = [observation(2) for _ in range(5)]
        for i in (1, 3):
            rows[i]['lit'][:] = 74
            rows[i]['graded'][:] = 69
            rows[i]['projected'][:, 0] = 69
        adjacent = np.ones(4, dtype=bool)
        runs = [excess.analyse(rows, adjacent, step) for step in [1, 2, 8]]
        self.assertEqual(runs[0], runs[1])
        self.assertEqual(runs[2], runs[1])
        for r in runs[0]:
            self.assertEqual(r['near'], 12)
            self.assertEqual((r['samples'], r['lit'], r['opaque']), (6, 6, 0))
            self.assertEqual((r['shown'], r['game'], r['excess'], r['quiet_game']), (6, 3, 3, 3))

    def test_count_no_missing_game_samples_as_still(self):
        rows = [observation(2) for _ in range(4)]
        rows[1]['hits'][0, 0, 2:] = (255, 0)
        rows[1]['graded'][0, 0] = 190
        result = excess.analyse(rows, np.array([True, True, False]))
        for r in result:
            self.assertEqual(r['samples'], 1)
            if r['kind'] == 'unpaired':
                self.assertEqual(r['shown'], 1)
                self.assertNotIn('game', r)
                self.assertNotIn('excess', r)
            else:
                self.assertEqual(r['excess'], 0)
        with self.assertRaises(ValueError):
            excess.analyse(rows, np.array([True, False, True]))


class MovingWindows(unittest.TestCase):
    def test_pair_cadence(self):
        ids = np.arange(12)
        ids[8:] += 1
        seq = np.array([4, 4, 4, 5, 5, 5, 6, 7, 7, 10, 9, 9], dtype='u4')
        clocks = np.arange(12)*15.
        clocks[-1] += 100
        adj = windows.adjacent_views(ids, seq, clocks, 50, True)
        self.assertEqual(adj.tolist(), [True]*7+[False]*4)
        self.assertEqual(windows.intervals(ids, seq, adj), {
            1: 'repeat_repeat', 2: 'repeat_new', 3: 'new_repeat',
            4: 'repeat_repeat', 5: 'repeat_new', 6: 'new_new'})
        self.assertEqual(windows.adjacent_views([1, 4], [4, 5], [0., 14.], 50, True).tolist(), [False])
        self.assertEqual(windows.adjacent_views([1, 4], [4, 5], [0., 14.], 50, False).tolist(), [True])
        self.assertFalse(windows.adjacent_views([1, 2], [4, 4], [0., 14.], 50, False)[0])

    def test_bounds(self):
        marker = Mock()
        marker.read_text.return_value = '0 0 5000 5000 9000 10000 10000 200'
        self.assertEqual(windows.offsets(marker, 200).tolist(), [[1, 1], [52, 52], [103, 103], [103, 1]])
        for bad in ['0 1', '500 ' * 8+'0', '0 '*7+'-1', '0 '*7+'10001']:
            marker.read_text.return_value = bad
            with self.assertRaises(ValueError):
                windows.offsets(marker, 200)

    def test_motion_alignment(self):
        # Ten metre wall with a fixed stripe. Moving the eye 10 cm to
        # the right moves the stripe one pixel left at this resolution.
        p = np.zeros(3, dtype=[('cy', 'f8'), ('cp', 'f8')])
        l = np.zeros(3, dtype=[(name, 'f8') for name in
                              'camX camY camZ lx ly lz ll lr ld lu lX lY lZ lW'.split()])
        l['lW'], l['ll'], l['lr'], l['ld'], l['lu'] = 1., -1.2, .8, -.8, 1.2
        l['camX'] = [400., 400.1, 400.2]
        frames = {i: observation(96, 96, 10, 1) for i in range(3)}
        for i, r in frames.items():
            for k in ['graded', 'projected', 'lit', 'opaque']:
                r[k][:, 50-i] = 100
        def triples(adjacency=(True, True), patch=1):
            return list(windows.follow(p, l, frames, np.arange(3), adjacency, 200, [96, 50], 0, patch))
        for patch in (1, 5):
            (i, z, v), = triples(patch=patch)
            self.assertEqual(i, 1)
            self.assertGreater(len(z), 6500)
            self.assertTrue(np.all(windows.reversal(v) == 0))
        self.assertEqual(triples((True, False)), [])
        frames[1]['graded'][48, 58] = 164
        self.assertEqual(windows.reversal(triples()[0][2])[..., 2].max(), 140)
        # The same change behind a new occluder cannot be measured.
        frames[2]['hits'][48, 57, :2] = np.array([4], dtype='<f2').view('u1')
        self.assertEqual(windows.reversal(triples()[0][2]).max(), 0)


if __name__ == '__main__':
    unittest.main()
