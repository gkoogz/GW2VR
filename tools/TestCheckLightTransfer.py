"""A fixed wall behind two desktop lenses and two wider eye images."""
import tempfile
import unittest
from pathlib import Path

import numpy as np

from CheckLightTransfer import study


class TestLightTransfer(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        w, h = 64, 48
        self.depth = np.full((h, w), .008, dtype="<f4")
        with (self.folder/'eyes.tsv').open('w') as eyes, (self.folder/'camera.tsv').open('w') as cameras:
            for i in (0, 1):
                print(i, 0, 5+i, w, h, 100, 1, .75, 1, -.08, 0, 0, 0, 1, 0, 0, 0,
                      -1.4, 1.4, -.75, .75, file=eyes)
                print(i, 15, 0, 0, 1, 0, 1, 0, 3*i, 0, 5000+i*600, file=cameras)
                self.depth.tofile(self.path(i, 'native-depth.f32'))
                np.full((h, w), .1, dtype="<f4").tofile(self.path(i, 'depth.f32'))
                for filename, value in [('native', 121), ('world', 145), ('clean', 145),
                                        ('recheck-old', 100), ('recheck-new', 145)]:
                    self.colour(i, filename, value)
                for tag in ('old', 'new'):
                    self.depth.tofile(self.path(i, 'recheck-'+tag+'.f32'))

    def path(self, pose, name):
        return self.folder/f'{pose:02d}-0-{name}'

    def colour(self, pose, name, value):
        self.path(pose, name+'.ppm').write_bytes(b'P6\n64 48\n255\n'+bytes([value])*(64*48*3))

    def compare(self, poses=(0, 1)):
        return study(self.folder, self.folder, poses, ['old', 'new'], 64)

    def test_translation(self):
        report = self.compare()
        self.assertEqual(report['interval_ms'], 600)
        for key in ('earlier', 'later'):
            old, new = report[key]['old'], report[key]['new']
            self.assertGreater(old['matched_n'], 100)
            self.assertEqual(old['matched_n'], old['revealed_n'])
            self.assertEqual(old['matched_mean'], 45)
            self.assertEqual(old['matched_over24'], new['matched_n'])
            self.assertEqual(new['matched_mean'], 0)
            self.assertEqual(new['direct_mean'], 0)
            self.assertGreater(new['motion_crossing_n'], 0)
            self.assertEqual(new['motion_crossing_sum'], 0)
        self.colour(1, 'recheck-new', 50)
        changed = self.compare()['earlier']['new']
        self.assertEqual(changed['motion_crossing_over64'], changed['motion_crossing_n'])
        self.assertEqual(changed['matched_mean'], 0)

    def test_distinct_witnesses(self):
        self.colour(0, 'native', 88)
        result = self.compare()['earlier']['old']
        self.assertGreater(result['revealed_n'], 0)
        self.assertEqual(result['matched_n'], 0)
        self.colour(1, 'clean', 33)
        self.assertIsNone(self.compare()['earlier']['old']['revealed_mean'])

    def test_reject_depth_or_time_change(self):
        with self.assertRaisesRegex(ValueError, 'chronological'):
            self.compare((1, 0))
        self.depth[0, 0] = 0
        self.depth.tofile(self.path(1, 'recheck-new.f32'))
        with self.assertRaisesRegex(ValueError, 'Depth changed'):
            self.compare()
