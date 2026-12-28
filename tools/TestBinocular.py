import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

from AttributeChanges import load_passes
from MeasureBinocular import compare, right_centres
from MeasureWindowMotion import transforms


class Stereo(unittest.TestCase):
    def test_opaque_source(self):
        p = np.ones(1, [('seq', 'u4')])
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path/'trace-windows.txt').touch()
            def record(stage):
                with (path/'passes.bin').open('wb') as f:
                    f.write(struct.pack('<4I', 0x31505647, 192, 192, 0))
                    for s in (8, 9, stage, 2, 3, 7):
                        f.write(struct.pack('<3I', 0, s, 1))
                        f.write(bytes([s])*192*192*4)
            def read():
                return load_passes(path, p, detail=True, windows=True)[0][0]
            record(12)
            with self.assertRaises(ValueError):
                read()
            (path/'trace-opaque-source').touch()
            row = read()
            self.assertEqual(row['source_opaque'][0, 0, 3], 12)
            self.assertEqual(row['projected'][0, 0, 3], 8)
            self.assertNotIn('normals', row)
            del row
            record(11)
            with self.assertRaises(ValueError):
                read()

    def test_order_and_selection(self):
        p = np.zeros(3, [('seq', 'u4')])
        p['seq'] = [1, 1, 2]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path/'trace-windows.txt').touch()
            (path/'trace-pairs').touch()
            with (path/'passes.bin').open('wb') as f:
                f.write(struct.pack('<4I', 0x31505647, 192, 192, 0))
                for i, seq in enumerate(p['seq']):
                    for eye in (0, 1):
                        for stage in (8, 9, 11, 2, 3, 6, 10, 7):
                            f.write(struct.pack('<3I', i, stage + 16*eye, seq))
                            f.write(bytes([10*eye+i+1])*192*192*4)
            with self.assertRaises(ValueError):
                load_passes(path, p, detail=True, windows=True)
            (path/'trace-stereo').touch()
            for eye in (0, 1):
                rows, dropped = load_passes(path, p, detail=True, windows=True, eye=eye)
                self.assertEqual(dropped, 0)
                self.assertEqual(len(rows), 3)
                self.assertEqual(len(rows[2]), 8)
                self.assertEqual(rows[1]['lit'][10, 10, 3], 10*eye+2)
                del rows
            # Invalid duplicate right-eye row. Never reassign to the next pair.
            with (path/'passes.bin').open('ab') as f:
                f.write(struct.pack('<3I', 2, 23, 2))
                f.write(bytes(192*192*4))
            with self.assertRaises(ValueError):
                load_passes(path, p, detail=True, windows=True, eye=1)

    def test_offset_from_asymmetric_optics(self):
        p = np.zeros(1, [('cy', float), ('cp', float)])
        l = np.zeros(1, [(k, float) for k in ('camX camY camZ '+ ' '.join(
            side+c for side in 'lr' for c in 'XYZWxyzlrdu')).split()])
        for side in 'lr':
            l[side+'W'] = 1
            l[side+'r'] = l[side+'u'] = 1
            l[side+'l'] = l[side+'d'] = -1
        l['ll'], l['lr'] = -1.3, .7
        l['rl'], l['rr'] = -.7, 1.3
        l['lx'], l['rx'] = -.032, .032
        # At 3.2 m the principal points are 300 pixels apart
        # and the separation of the eyes contributes 10 more.
        proposed = right_centres(p, l, [0], 1000, [[552, 452], [52, 452]], 3.2)
        self.assertEqual(proposed, [[2900, 5000], None])
        m, a = transforms(p, l, [0], 1000, [552, 452], 0)
        n, b = transforms(p, l, [0], 1000, [242, 452], 1)
        for x, y in [(0, 0), (42, 52), (95, 95)]:
            self.assertTrue(np.allclose(m[0] @ [x, y, 1]*3.2+a[0],
                                        n[0] @ [x, y, 1]*3.2+b[0]))

    def test_alignment_and_occlusion(self):
        p = np.zeros(1, [('cy', float), ('cp', float)])
        l = np.zeros(1, [(k, float) for k in ('camX camY camZ '+ ' '.join(
            side+c for side in 'lr' for c in 'XYZWxyzlrdu')).split()])
        for side in 'lr':
            l[side+'W'] = 1
            l[side+'r'] = l[side+'u'] = 1
            l[side+'l'] = l[side+'d'] = -1
        l['lx'], l['rx'] = -.032, .032
        m, origin = transforms(p, l, [0], 200, [50, 50], 0)
        m2, destination = transforms(p, l, [0], 200, [50, 50], 1)
        # At 3.2 m, these rays see the same point two pixels apart.
        z = np.full((96, 96), 3.2, 'f')
        depth = z.copy()
        left = np.zeros((96, 96, 6), 'f')
        right = np.zeros_like(left)
        left[:, 48, :4] = right[:, 46, :4] = 90
        left[:, :, 4] = right[:, :, 4] = 1

        def check():
            return compare((z, left), (depth, right), m[0], np.linalg.inv(m2[0]),
                           origin[0]-destination[0], 2)

        delta, paired, interior = check()
        self.assertTrue(paired.all() and interior.all())
        self.assertGreater(len(delta), 7000)
        self.assertLess(np.abs(delta).max(), .01)
        right[42, 46, 2] += 80
        self.assertEqual(check()[0].max(), 80)
        depth[42, 46] = 1
        self.assertLess(np.abs(check()[0]).max(), .01)


if __name__ == '__main__':
    unittest.main()
