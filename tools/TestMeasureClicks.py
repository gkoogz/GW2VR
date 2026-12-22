import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
    from MeasureClicks import review
except ModuleNotFoundError:
    np = None


@unittest.skipIf(np is None, "NumPy is optional")
class TestMeasureClicks(unittest.TestCase):
    def run_trace(self, jump=False, missing=False, move=False):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            series = root / "series" / "01"
            series.mkdir(parents=True)
            (root / "pointer.tsv").write_text(
                "100 button 10 50 513 1 10 50 1 0 0 1 0 0\n"
                "128 button 10 50 514 0 10 50 1 0 0 0 0 0\n")
            samples, axis = [], []
            for index in range(12):
                t = 20 + 20 * index
                delta = 80 if (t >= 100 and jump) or (t < 60 and move) else 0
                axis.append(f"{t} {10+delta} 50")
                if missing and t == 100:
                    samples.append(f"{index} {t} 0")
                    continue
                u = .5 + delta / 160
                z = 0 if missing and t > 100 else -1
                samples.append(f"{index} {t} 1 {t} {u} .5 {u} .5 {z} 1 1 "
                               "0 0 0 0 0 0 1 0 0 1 0 0")
            (series / "tip.tsv").write_text("\n".join(samples))
            (root / "axis.tsv").write_text("\n".join(axis))
            return review(root)["01"][0]

    def test_jump_after_down_is_counted(self):
        result = self.run_trace(jump=True)
        self.assertTrue(result["stationary_before"])
        self.assertEqual(result["max_client_delta_px"], 80)
        self.assertEqual(result["peak_step_deg"], 45)

    def test_no_false_pass_from_missing_tip(self):
        result = self.run_trace(missing=True)
        self.assertEqual(result["hidden"], 1)
        self.assertGreater(result["unpinned"], 0)
        self.assertIsNone(result["peak_step_deg"])

    def test_travel_is_labeled(self):
        result = self.run_trace(move=True)
        self.assertFalse(result["stationary_before"])
        self.assertEqual(result["peak_step_deg"], 0)
