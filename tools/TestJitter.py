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
    from MeasureJitter import expected, frustum, images, measure, motion, turn


@unittest.skipUnless(cv2 is not None, "Install opencv-python-headless for recorded eye motion")
class EyeMotionTests(unittest.TestCase):
    @staticmethod
    def texture():
        pixels = np.random.default_rng(34).integers(0, 256, (280, 300), dtype='uint8')
        return cv2.GaussianBlur(pixels, (5, 5), .9)

    def test_expected_rotation_and_recoil(self):
        a = self.texture()
        angles = [dict(yaw=y, pitch=p) for y, p in [(3.137, -.16), (-3.129, -.149)]]
        row = dict(ll=-1.70, lr=1.18, ld=-1.74, lu=1.15, rl=-1.19, rr=1.66, rd=-1.72, ru=1.17)
        self.assertLess(abs(turn(angles[0]['yaw'], angles[1]['yaw'])), .02)
        for eye in range(2):
            ray = frustum(row, eye, a.shape[1], a.shape[0])
            h = expected(*angles, ray, ray)
            # Six full-size pixels at quarter resolution, added to the
            # actual asymmetric lens rotation. A sign error must fail.
            shift = np.array([[1., 0., 1.5], [0., 1., -.75], [0., 0., 1.]])
            for d, truth in [(h, [0, 0]), (shift@h, [6, -3])]:
                b = cv2.warpPerspective(a, d, (a.shape[1], a.shape[0]), flags=cv2.INTER_CUBIC)
                samples = motion(a, b, h)
                self.assertGreater(len(samples), 70)
                self.assertTrue(np.allclose(np.median(samples[:, 2:], axis=0), truth, atol=.16))
        self.assertFalse(len(motion(np.zeros_like(a), a, np.eye(3))))

    def test_stereo_and_gaps(self):
        with tempfile.TemporaryDirectory() as folder:
            d = Path(folder)
            a = self.texture()
            (d/'pairs.tsv').write_text("ms tick seq yaw pitch desk cy\n" +
                                       ''.join(f"{500+i*15} {i} {1+(i==1)} 0 0 0 0\n" for i in range(4)))
            (d/'frusta.tsv').write_text("tick seq ll lr ld lu rl rr rd ru\n" +
                                        ''.join(f"{i} {1+(i==1)} -1 1 -1 1 -1 1 -1 1\n" for i in range(4)))
            path = d/'steady.bin'
            with path.open('wb') as f:
                f.write(struct.pack("<4I", 0x31525647, 300, 280, 1))
                for i in range(4):
                    for k in range(2):
                        if i == 1 and k == 1:
                            continue
                        f.write(struct.pack("<3I", i, k, 1+(i==1)))
                        f.write((np.roll(a, 2, axis=1) if i == 1 else a).tobytes())
            report, data = measure(d)
            self.assertEqual(report['tracked'], 4)
            self.assertEqual(report['unavailable'], 1)
            self.assertEqual(report['base']['over_one_px'], 2)
            self.assertEqual(report['reuse']['over_one_px'], 0)
            self.assertTrue(np.allclose(data[:2, 4], [8, -8], atol=.1))
            with path.open('ab') as f:
                f.write(b'!')
            with self.assertRaises(ValueError):
                images(path)

    def test_bad_lens(self):
        with self.assertRaises(ValueError):
            frustum(dict(ll=-1, lr=np.inf, ld=-1, lu=1), 0, 200, 200)


if __name__ == '__main__':
    unittest.main()
