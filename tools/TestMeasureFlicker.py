"""Synthetic checks for stationary comparisons without private game captures."""
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import numpy as np

from AttributeChanges import load_passes
from CheckContours import compare, filter_eye, run
from MeasureFlicker import measure, rectangle, stats


class Flicker(unittest.TestCase):
    def test_depth_guide_only_for_selected_variant(self):
        colour = np.full((2, 2, 3), 67, dtype='u1')
        z = np.full((2, 2), .4, dtype='f')
        f = SimpleNamespace(r={'id': 'test', 'pose': 3},
                            runs={'a': (colour, z), 'b': (colour, z)})
        def output(command, **kwargs):
            command[3].write_bytes(b'P6\n2 2\n255\n'+(colour+1).tobytes())
        with tempfile.TemporaryDirectory() as folder, patch('CheckContours.subprocess.run', side_effect=output) as call:
            root=Path(folder)
            filter_eye(f, root, Path('EdgeSmoothTests.exe'), ['b'])
            first, second = (c.args[0] for c in call.call_args_list)
            self.assertEqual(first[3].parent.parent,root)
            self.assertEqual(len(first), 4)
            self.assertFalse(first[3].exists())
            self.assertNotIsInstance(f.runs['a'][0], np.memmap)
            self.assertEqual(second[4], root/'test/03-0-recheck-b.f32')
            self.assertTrue(np.all(f.runs['b'][0] == colour+1))
            self.assertIs(f.runs['b'][1], z)
        with self.assertRaisesRegex(ValueError, 'Specify'):
            run(None, ['a'], None, [], [], 0, 1, guide=['a'])
        with self.assertRaisesRegex(ValueError, 'Specify'):
            run(None, ['a'], None, [], [], 0, 1, smooth=Path('exe'), guide=['b'])

    def test_static_population_precedes_recovery(self):
        original = np.array([[.008, .008], [.008, 0]], dtype='f')
        material = np.full((2, 2, 3), 100, dtype='u1')
        def frame(i):
            e = np.zeros(22)
            e[2] = i
            color, depth = material.copy(), original.copy()
            if i:
                color[0, 0], depth[0, 0] = 200, .01
                depth[1, 1] = .01
            return SimpleNamespace(nz=original, eye=material, w=2, h=2, e=e, time=70*i,
                                   c=np.array([0, 0, 0, 0, 1, 0, 1, 0, 0, 0]),
                                   runs={'old': (color, depth), 'new': (material, original)})
        a, b = frame(0), frame(1)
        region = [0, 0, 2, 2]
        result = compare(a, b, region, 4, 45)
        self.assertEqual(result['stable'], 3)
        runs = result['candidates']
        self.assertEqual(runs['old']['stable']['large_with_one_repair'], 1)
        self.assertEqual(runs['new']['stable']['severe'], 0)
        self.assertEqual(runs['old']['gaps_filled'], 1)
        b.runs['old'][1][0, 1] = 0
        with self.assertRaisesRegex(ValueError, 'Missing'):
            compare(a, b, region, 4, 45)
        b.e[10] = .02
        with self.assertRaisesRegex(ValueError, 'same camera'):
            compare(a, b, region, 4, 45)

    def test_no_unsigned_wrap_and_no_reversal_across_a_gap(self):
        signal = np.array([250, 4, 250, 4, 250, 249, 221], dtype='u1')[:, None]
        material = np.array([3, 3, 3, 0, 1, 2, 3], dtype='u1')[:, None]
        result = stats(signal, np.array([1, 1, 0, 1, 1, 1], bool), 28, material)
        self.assertEqual(result['comparisons'], 5)
        self.assertEqual(result['jumps'], 3)
        self.assertEqual(result['triples'], 3)
        self.assertEqual(result['reversals'], 1)
        self.assertEqual(result['jumps_with_steady_green'], 2)

    def test_old_measurements_are_not_silent_zeroes(self):
        with tempfile.TemporaryDirectory() as path:
            with (Path(path)/'passes.bin').open('wb') as f:
                np.array([0x31505647, 192, 192, 0, 0, 2, 3], dtype='<u4').tofile(f)
                f.write(bytes(192*192*4))
            pairs = np.array([(3,)], dtype=[('seq', '<u4')])
            self.assertEqual(load_passes(Path(path), pairs)[0][0]['opaque'].shape[-1], 3)
            with self.assertRaisesRegex(ValueError, 'native pixel'):
                load_passes(Path(path), pairs, detail=True)

    def test_unusable_region_and_no_triples(self):
        with self.assertRaises(ValueError):
            rectangle((2, 0, 2, 4))
        with self.assertRaisesRegex(ValueError, 'three views'):
            stats(np.arange(4, dtype='u1'), np.array([True, False, True]), 28)

    def test_repeat_and_camera_guards(self):
        names = ('yaw', 'pitch', 'desk', 'cy', 'cp', 'ms', 'seq')
        pairs = np.zeros(5, dtype=[(k, 'f8') for k in names])
        pairs['ms'] = [4000, 4010, 4040, 4080, 4120]
        pairs['seq'] = [1, 1, 2, 3, 4]
        names = ('h', 'v', 'camX', 'camY', 'camZ') + tuple(
            s+i for s in 'lr' for i in 'XYZWxyzlrdu')
        lens = np.zeros(5, dtype=[(k, 'f8') for k in names])
        for side in 'lr':
            lens[side+'l'], lens[side+'r'] = -1, 1
            lens[side+'d'], lens[side+'u'] = -1, 1
        image = np.zeros(10, dtype=[('eye', 'u1'), ('pair', '<u4'), ('image', 'u1', (32, 32))])
        image['eye'] = np.arange(10) % 2
        image['pair'] = np.arange(10) // 2
        image['image'][2, 3, 3] = 255
        reads = {i: {stage: np.full((24, 24, 4), 255 if i == 2 else 0, dtype='u1')
                     for stage in ['opaque', 'lit', 'graded']} for i in (0, 2, 3, 4)}
        with patch('MeasureFlicker.load_trace', return_value=(pairs, lens, image, 0)), \
                patch('MeasureFlicker.load_passes', return_value=(reads, 0)):
            region = (0, 0, 24, 24)
            data = measure(None, region)
            self.assertEqual(data['graded']['single']['reversals'], 24*24)
            self.assertEqual(data['l_repeat'], dict(pairs=1, changed=1, jumps=1, samples=16))
            self.assertEqual(data['r_repeat']['changed'], 0)
            lens['ry'][1] = .00006
            self.assertEqual(measure(None, region)['adjacent'], 3)
            lens['ry'][1] = .00011
            with self.assertRaisesRegex(ValueError, 'View changed'):
                measure(None, region)
            lens['ry'][1] = 0
            lens['rY'][1] = .00006
            with self.assertRaisesRegex(ValueError, 'View changed'):
                measure(None, region)
            lens['rY'][1] = 0
            image['eye'][:] = 0
            with self.assertRaisesRegex(ValueError, 'eye r'):
                measure(None, region)


if __name__ == '__main__':
    unittest.main()
