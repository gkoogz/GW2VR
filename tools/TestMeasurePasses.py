from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from MeasurePasses import MARKS, analyze, passes


class MeasurePassesTests(unittest.TestCase):
    def setUp(self):
        self.stamps = [None] * len(MARKS)
        for i, (idx, _) in enumerate(MARKS):
            self.stamps[idx] = float(i)

    def test_per_pair(self):
        self.assertEqual(set(range(41)), {i for i, _ in MARKS})
        data = passes(self.stamps)
        self.assertEqual(data['geometry'], 2)
        self.assertEqual(data['mirror_guide'], 2)
        self.assertEqual(data['reference'], 1)
        self.assertEqual(data['reflection'], 2)
        self.assertEqual(data['total'], 40)
        self.assertEqual(sum(data.values()), 80)

    def test_missing_and_reordered(self):
        self.stamps[19:24] = [-1] * 5
        data = passes(self.stamps)
        self.assertNotIn('reference', data)
        self.assertEqual(data['lighting_setup'], 6)
        self.stamps[7] = 1
        self.assertIsNone(passes(self.stamps))
        self.stamps[7] = float('nan')
        self.assertIsNone(passes(self.stamps))
        self.assertIsNone(passes(self.stamps[:19]))

    def test_submission_window(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            series = root / 'series/01'
            series.mkdir(parents=True)
            (series / 'pairs.tsv').write_text('ms tick seq sceneAge\n5 10 1 0\n'
                                             '1300 1305 2 80\n1310 1315 2 90\n1330 1335 3 70\n')
            line = ' '.join(map(str, self.stamps))
            (root / 'passes.tsv').write_text(f'15 1 0 {line}\n1305 2 1 {line}\n'
                                              f'1310 2 0 {line}\n1325 2 0 0 1\n1356 5 0 {line}\n')
            r = analyze(root)
            self.assertEqual(r['pairs'], 3)
            self.assertEqual(r['pairs_per_second'], 66.67)
            self.assertEqual(r['incomplete'], 1)
            self.assertEqual(r['gpu_ms']['reused']['geometry']['n'], 1)
            self.assertEqual(r['gpu_ms']['updated']['geometry']['n'], 1)
            self.assertEqual(r['interval_ms']['p95'], 19.5)
            with self.assertRaises(ValueError):
                analyze(root, 1400)


if __name__ == '__main__':
    unittest.main()
