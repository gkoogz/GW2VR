import tempfile
import unittest
from pathlib import Path

from MeasureRetained import summarize


class DrawCounts(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.base = Path(folder.name)
        self.log = self.base / 'owners.tsv'
        self.image = self.base / '00-0-owners.ppm'
        self.log.write_text('# example\n0 1 2 0 12 32 1 0\n0 2 3 0 15 24 2 1\n'
                            '0 3 3 0 3 24 9 1\n2 1 4 0 21 32 1 0\n')

    def test_missing_image_is_unknown(self):
        out = summarize([self.base, self.base])
        self.assertEqual(out['views'], 2)
        self.assertEqual(out['submitted']['retained_indices'], 57)
        self.assertEqual(out['imaged_only'], {})

    def test_only_observed_views_contribute(self):
        self.image.write_bytes(b'P6\n3 1\n255\n' + bytes([1, 0, 127, 3, 0, 127, 2, 0, 0]))
        out = summarize([self.base])
        self.assertEqual(out['left_eye_images'], 1)
        self.assertEqual(out['imaged_only']['retained_empty_draws'], 1)
        self.assertEqual(out['imaged_only']['retained_empty_indices'], 30)
        self.assertEqual(out['imaged_only']['retained_pixels'], 1)
        self.assertEqual(out['imaged_only']['primary_draws'], 1)

    def test_size_screen_includes_instances_and_preserves_all_draws(self):
        self.log.write_text('0 1 2 0 65535 32 5 0\n'
                            '0 2 2 0 6144 32 16 1\n0 3 2 0 98304 32 1 1\n'
                            '0 4 2 0 98307 32 1 1\n0 5 2 0 2046 32 1 1\n'
                            '0 6 2 0 65538 32 1 1\n'
                            '1 1 2 0 65535 32 5 0\n1 2 2 0 2049 32 1 1\n')
        out = summarize([self.base])
        self.assertEqual(out['submitted']['retained_draws'], 6)
        self.assertEqual(out['poses_over_size_threshold'], 1)
        self.assertEqual(out['retained_indices_in_size_range'], 262146 + 2049)
        self.assertEqual(out['indices_in_range_in_large_poses'], 262146)

    def test_invalid_ownership(self):
        for content in (b'', bytes([0, 0, 0]), bytes([0, 1, 127]), bytes([0, 0, 127])):
            self.image.write_bytes(b'P6\n1 1\n255\n' + content)
            with self.assertRaises(ValueError):
                summarize([self.base])

    def test_incomplete_or_appended(self):
        text = self.log.read_text()
        for broken in (text + text, text.replace('0 2 3', '0 5 3')):
            self.log.write_text(broken)
            with self.assertRaises(ValueError):
                summarize([self.base])


if __name__ == '__main__':
    unittest.main()
