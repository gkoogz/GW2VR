import tempfile
import unittest
from pathlib import Path

from MeasureParticles import report


class ParticleCadence(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.path = Path(d.name)
        self.trace = self.path / "particle-pair.tsv"
        self.ref = self.path / "animation-eyes.tsv"

    def write(self, *samples):
        lines, refs = [], []
        for tick, seq, base, ordinal, time, count, n, indices in samples:
            for i in (0, 1):
                lines.append(f"{tick} {seq} {i} {base} {ordinal} {time} {count} {n} {indices}\n")
                refs.append(f"{tick} {base} {seq} {i} 0 0 0 0 0 0\n")
        self.trace.write_text("".join(lines), encoding="ascii")
        self.ref.write_text("".join(refs), encoding="ascii")

    def test_each_new_source_counts_once(self):
        self.write((75, 5, 60, 1, 70, 4, 3, 12),
                   (100, 6, 80, 2, 90, 8, 4, 24),
                   (112, 6, 80, 2, 90, 8, 4, 24),
                   (125, 6, 80, 3, 110, 8, 7, 36))
        stats = report(self.path)
        self.assertEqual(stats["pairs_checked"], 4)
        self.assertEqual(stats["pairs"], 3)
        self.assertEqual(stats["effect_packets"]["hz"], 40)
        self.assertEqual(stats["refreshed_fraction"], .625)
        self.assertEqual(stats["advance_over_scene_ms"]["median"], 10)
        self.assertEqual(stats["packet_age_ms"]["median"], 15)

    def test_empty_scene_and_stale_draws(self):
        self.write((100, 6, 80, 0, 0, 0, 0, 0), (110, 6, 80, 0, 0, 0, 0, 0))
        stats = report(self.path)
        self.assertIsNone(stats["packet_age_ms"])
        self.assertIsNone(stats["refreshed_fraction"])
        self.assertEqual(stats["effect_packets"]["distinct"], 0)
        for tail in [(2, 79, 3, 2, 6), (1, 90, 3, 0, 0), (2, 90, 2, 3, 12)]:
            self.write((100, 6, 80, 0, 0, 4, 0, 0), (110, 6, 80, *tail))
            with self.assertRaisesRegex(ValueError, "counters"):
                report(self.path)

    def test_disagreeing_eyes_and_missing_pairs(self):
        self.write((100, 6, 80, 1, 90, 4, 3, 9), (110, 6, 80, 2, 100, 4, 4, 18))
        lines = self.trace.read_text().splitlines(True)
        self.trace.write_text("".join(lines).replace("4 3 9", "4 2 6", 1))
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            report(self.path)
        self.trace.write_text("".join(lines[:2]))
        with self.assertRaisesRegex(ValueError, "ended"):
            report(self.path)
        self.trace.write_text("".join(lines[2:]))
        with self.assertRaisesRegex(ValueError, "diverge"):
            report(self.path)


if __name__ == "__main__":
    unittest.main()
