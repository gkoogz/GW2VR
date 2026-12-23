import tempfile
import unittest
from pathlib import Path

from MeasureAnimation import draw_sample, report


class MotionCadence(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name)
        self.eyes = self.path / "animation-eyes.tsv"

    def pairs(self, *samples):
        lines = []
        for row in samples:
            for eye in (0, 1):
                lines.append(" ".join(str(n) for n in row[:3] + (eye,) + row[3:]))
        self.eyes.write_text("\n".join(lines) + "\n", encoding="ascii")

    def test_retained_gap_is_limited_to_two_intervals(self):
        held = 5 + (241 << 16) + (2 << 25)
        sample = (500, 30, 9, 0, 6, 2, 2, 1, 9, 390)
        self.assertEqual(draw_sample(sample, held), (2, (9, 2), 150, True))
        with self.assertRaises(ValueError):
            draw_sample(sample, held + (1 << 16))

    def test_early_adoption_and_missing_part(self):
        self.pairs((100, 80, 6, 2, 2, 2, 2, 6, 90, 3, 5),
                   (115, 80, 6, 1, 1, 2, 1, 7, 105, 3, 4),
                   (130, 105, 7, 0, 0, 2, 0, 0, 0, 6, 8),
                   (145, 105, 7, 2, 2, 2, 2, 7, 135, 7, 9))
        samples = [(6, 1, 12), (6, 2, 13), (7, 3, 12), (7, 4, 13)]
        (self.path / "structure.tsv").write_text("".join(
            f"{s} {d} {k} 1 42 32 1 50 400 8 0 0 0 0 0 0\n" for s, d, k in samples))
        (self.path / "residency.tsv").write_text("6 10 6 1000 800 500 200\n7 4 2 200 100 70 60\n")
        out = report(self.path, shapes=[12, 13])
        self.assertEqual(out["full_scenes"]["distinct"], 2)
        self.assertEqual(out["pose_samples"]["distinct"], 3)
        self.assertEqual(out["pose_samples"]["reversals"], 0)
        self.assertEqual(out["shapes"][12]["reversals"], 0)
        self.assertEqual(out["shapes"][13]["reversals"], 1)
        self.assertEqual(out["refreshed_skin_fraction"], .625)
        self.assertEqual(out["mesh_transfers"]["eligible_bytes_skipped"], .75)

        self.assertEqual(out["bindings"]["older_bindings"], 1)
        self.assertEqual(out["bindings"]["backward_ms"]["median"], 10)

    def test_different_cameras_and_retained_bindings(self):
        # Draw 2 keeps scene 6, ordinal 2 across two partial refreshes.
        held = 5 + (16 << 16) + (1 << 24) + (2 << 25)
        self.pairs((100, 80, 6, 2, 2, 2, 2, 6, 90, 3, 5),
                   (115, 80, 6, 1, 2, 2, 2, 7, 105, 3, held),
                   (120, 80, 6, 2, 2, 2, 2, 7, 110, 3, held + (5 << 16)),
                   (125, 105, 7, 0, 0, 1, 0, 0, 0, 4))
        (self.path / "structure.tsv").write_text("6 2 13 1 42 32 1 50 400 8 0 0 0 0 0 0\n")
        out = report(self.path, shapes=[13])
        self.assertEqual(out["bindings"]["older_bindings"], 0)
        self.assertEqual(out["bindings"]["held_bindings"], 2)
        self.assertEqual(out["bindings"]["changes"], 2)
        self.assertEqual(out["shapes"][13]["distinct"], 1)

    def test_rigid_only_refresh_cannot_advance_held_skin(self):
        held = 3 + (26 << 16) + (1 << 24) + (2 << 25)
        self.pairs((100, 80, 6, 2, 1, 1, 1, 6, 90, 3),
                   (120, 80, 6, 2, 2, 1, 1, 7, 115, held),
                   (130, 105, 7, 3, 1, 1, 0, 7, 125, 8))
        out = report(self.path)
        self.assertEqual(out["pose_samples"]["distinct"], 2)
        self.assertEqual(out["pose_samples"]["reversals"], 0)
        self.assertEqual(out["pose_age_ms"], dict(median=25, p95=30))
        self.assertEqual(out["oldest_skin_age_ms"], out["pose_age_ms"])

    def test_invalid_retained_timestamp_and_duplicates(self):
        for packed in (3, 5 + (122 << 16) + (1 << 25), 5 + (1 << 16) + (3 << 25)):
            self.pairs((100, 80, 6, 2, 2, 2, 2, 6, 90, 3, 5),
                       (115, 80, 6, 3, 2, 2, 2, 6, 105, 3, packed))
            with self.assertRaises(ValueError):
                report(self.path)

    def test_no_skin_is_not_a_pose(self):
        self.pairs((100, 60, 6, 0, 0, 0, 0, 0, 0), (125, 100, 7, 0, 0, 0, 0, 0, 0))
        out = report(self.path)
        self.assertEqual(out["pose_samples"]["distinct"], 0)
        self.assertIsNone(out["pose_age_ms"])
        self.assertIsNone(out["refreshed_skin_fraction"])

    def test_per_eye_disagreement_and_incomplete_pair(self):
        self.pairs((100, 80, 6, 2, 1, 2, 1, 6, 90, 3, 4), (105, 80, 6, 2, 1, 2, 1, 6, 90, 3, 4))
        raw = self.eyes.read_text()
        self.eyes.write_text(raw.replace("90 3 4", "90 2 5", 1))
        with self.assertRaisesRegex(ValueError, "inconsistent eyes"):
            report(self.path)
        self.eyes.write_text("\n".join(raw.splitlines()[:-1]))
        with self.assertRaisesRegex(ValueError, "Unpaired"):
            report(self.path)

    def test_counts_cannot_exceed_source(self):
        self.pairs((100, 80, 6, 3, 1, 1, 2, 6, 90), (105, 80, 6, 0, 0, 1, 0, 0, 0))
        with self.assertRaisesRegex(ValueError, "draw counts"):
            report(self.path)


if __name__ == "__main__":
    unittest.main()
