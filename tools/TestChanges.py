import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

try:
    import cv2
except ImportError:
    cv2 = None

if cv2 is not None:
    from MeasureChanges import align, change, measure, regions


@unittest.skipUnless(cv2 is not None, "Install OpenCV for recorded stereo image checks")
class Changes(unittest.TestCase):
    def test_validity(self):
        a = np.full((90, 112), 120, np.uint8)
        first = align(a, np.eye(3))
        translated = align(a, np.array([[1., 0., 43.25], [0., 1., 6.5], [0., 0., 1.]]))
        behind = align(a, -np.eye(3))
        self.assertFalse(np.any(behind[1]))
        score, valid = change(first, translated)
        self.assertGreater(valid.sum(), 1000)
        self.assertFalse(valid[:, -44:].any())
        self.assertFalse(score.any())
        b = a.copy()
        b[37:55, 44:68] = 20
        event = regions(change(first, align(b, np.eye(3)))[0], 20)
        self.assertEqual(len(event), 1)
        n, x, y, w, h, peak = event[0]
        self.assertGreater(n, 350)
        self.assertGreater(peak, 90)
        self.assertTrue(x < 56 < x+w and y < 46 < y+h)

    def test_excluded_gaps_and_single_eye(self):
        with tempfile.TemporaryDirectory() as folder:
            d = Path(folder)
            seq = [1, 2, 3, 3, 4, 5]
            (d/'pairs.tsv').write_text('ms tick seq yaw pitch desk cy\n' +
                                       ''.join(f'{1250+i*15} {i} {s} 0 0 0 0\n' for i, s in enumerate(seq)))
            (d/'frusta.tsv').write_text('tick seq ll lr ld lu rl rr rd ru\n' +
                                        ''.join(f'{i} {s} -1 1 -1 1 -1 1 -1 1\n' for i, s in enumerate(seq)))
            path = d/'steady.bin'
            with path.open('wb') as f:
                f.write(struct.pack('<4I', 0x31525647, 120, 96, 1))
                for i, s in enumerate(seq):
                    for e in range(2):
                        if i == 4 and e == 1:
                            continue
                        image = np.full((96, 120), 240, np.uint8)
                        if (i == 1 and not e) or i == 2:
                            image[10:40, 17:37] = 30
                        if i >= 2:
                            image[60:82, 70+2*e:86+2*e] = 110
                        f.write(struct.pack('<3I', i, e, s))
                        f.write(image.tobytes())
            result, events = measure(d)
            self.assertEqual(result['incomplete'], 2)
            self.assertEqual(result['left']['transitions'], 2)
            self.assertEqual({e[0] for e in events if e[3] == 'shared'}, {2})
            self.assertEqual({e[3] for e in events if e[0] == 1}, {'left'})
            self.assertEqual(measure(d, every=True)[0]['shared']['transitions'], 3)
            with self.assertRaises(ValueError):
                measure(d, threshold=0)
            with self.assertRaises(ValueError):
                measure(d, warmup=2000)


if __name__ == '__main__':
    unittest.main()
