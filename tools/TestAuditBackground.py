import tempfile
import unittest
from pathlib import Path

from AuditBackground import audit


class TestInputAudit(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.log = self.folder / "late-11.tsv"
        self.log.write_text("start 2 2 1 87\n"
                            "draw 1 99 6 12 1 0 5 2 1 0 0 0 0 0 0\n"
                            "draw 2 21 6 28 1 0 5 2 1 20480 1 20481 0 20480 4 version=2\n"
                            "end 3 2\n")
        self.original = bytes([3, 4, 5, 0]) * 2
        lit = bytes([10, 20, 240, 0]) + self.original[4:]
        self.raw = self.folder / "late-11.rgba"
        self.raw.write_bytes(self.original + lit + self.original)
        for name in ("fx", "composed"):
            (self.folder / f"11-0-{name}.ppm").write_bytes(
                b"P6\n2 2\n255\n" + bytes([5, 4, 3]) * 4)

    def test_exact_reset(self):
        result = audit(self.folder)
        self.assertTrue(result["complete"])
        self.assertEqual(result["exact_reset"], 1)
        self.assertEqual(result["readers"][0]["version"], 2)

    def test_missing_end_or_sample(self):
        original = self.log.read_text()
        self.log.write_text(original.split("end ")[0])
        with self.assertRaises(ValueError):
            audit(self.folder)
        self.log.write_text(original)
        self.raw.write_bytes(self.raw.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            audit(self.folder)

    def test_source_coordinates_and_incomplete_replay(self):
        # The sampled row in the 2x2 reference is y=1. At 5x4 this
        # corresponds to desktop texels (1,3) and (3,3).
        log = self.folder / "original-11.tsv"
        log.write_text(self.log.read_text())
        (self.folder / "original-11.rgba").write_bytes(self.raw.read_bytes())
        pixels = bytearray(bytes([5, 4, 3]) * 20)
        for stage in ("before", "after"):
            if stage == "after":
                for x in (0, 1):
                    pixels[(15 + x) * 3] = 240
            (self.folder / f"11-0-{stage}.ppm").write_bytes(b"P6\n5 4\n255\n" + pixels)
        report = audit(self.folder, original=True)["comparison"]
        self.assertEqual(report, dict(sample_count=2, game_changes=1, initial_differences=0,
                                      missing=1, unexpected=0, different=0, mismatched=1))
        log.write_text(log.read_text().replace("end 3 2", "end 3 4"))
        self.assertNotIn("missing", audit(self.folder, original=True)["comparison"])

    def test_matched_depth_control(self):
        meta = self.folder / "control-11.tsv"
        meta.write_text(self.log.read_text())
        raw = self.folder / "control-11.rgba"
        raw.write_bytes(self.original * 3)
        trial = audit(self.folder, compare_depth=True)["depth"]
        self.assertEqual((trial["newly_active"], trial["newly_inactive"]), (1, 0))
        self.assertEqual(trial["final_differences"], 0)
        self.assertEqual(trial["draws"], [dict(draw=2, elements=6, prior=0, current=1, added=1, lost=0)])
        raw.write_bytes(bytes(8) + self.original * 2)
        with self.assertRaises(ValueError):
            audit(self.folder, compare_depth=True)
        raw.write_bytes(self.original * 3)
        meta.write_text(self.log.read_text().replace("version=2", "version=3"))
        with self.assertRaises(ValueError):
            audit(self.folder, compare_depth=True)

    def test_control_and_budget(self):
        final = self.folder / "11-0-composed.ppm"
        final.write_bytes(final.read_bytes()[:-1] + b"x")
        with self.assertRaises(ValueError):
            audit(self.folder)
        self.log.write_text(self.log.read_text().replace("end 3 2", "end 3 4"))
        result = audit(self.folder)
        self.assertFalse(result["complete"])
        self.assertEqual(result["measured"], 2)
        self.assertEqual(result["draws"], 4)
