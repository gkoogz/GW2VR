from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest

from CompareLinks import analyze


class CompareLinksTests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        (self.root/'complete').touch()
        counts = []
        for eye in (0, 1):
            for stage in ('main', 'effects'):
                counts.append(f'5 {eye} links-{stage}-full 3\n')
                for mode in ('full', 'live'):
                    (self.root/f'05-{eye}-links-{stage}-{mode}.ppm').write_bytes(
                        b'P6\n2 1\n255\n\x00\x11\x22\x33\x44\x55')
            for mode in ('full', 'live'):
                (self.root/f'05-{eye}-links-z-{mode}.f32').write_bytes(struct.pack('<ff', 0, .5))
        self.counts = self.root/'links.tsv'
        self.counts.write_text(''.join(counts), encoding='ascii')

    def test_both_eyes_and_passes(self):
        r = analyze(self.root)
        self.assertEqual((r['compared'], r['substitutions'], r['mismatches']), (6, 12, []))

    def test_one_byte_differences(self):
        for name in ('05-0-links-z-live.f32', '05-1-links-effects-live.ppm'):
            p = self.root/name
            b = p.read_bytes()
            p.write_bytes(b[:-1]+bytes([b[-1]^1]))
        self.assertEqual(analyze(self.root)['mismatches'],
                         ['05-0-links-z-full.f32', '05-1-links-effects-full.ppm'])

    def test_reject_missing_or_invalid_evidence(self):
        original = self.counts.read_text()
        for data in ('', original+original, original.replace(' 3\n', ' 0\n'),
                     '\n'.join(original.splitlines()[:-1])):
            self.counts.write_text(data, encoding='ascii')
            with self.assertRaises(ValueError):
                analyze(self.root)
        self.counts.write_text(original, encoding='ascii')
        (self.root/'05-1-links-z-full.f32').write_bytes(b'\0'*8)
        with self.assertRaises(ValueError):
            analyze(self.root)

    def test_incomplete_or_short_image(self):
        (self.root/'05-1-links-main-full.ppm').write_bytes(b'P6\n2 1\n255\nabc')
        with self.assertRaises(ValueError):
            analyze(self.root)
        (self.root/'complete').unlink()
        with self.assertRaisesRegex(ValueError, 'complete'):
            analyze(self.root)
