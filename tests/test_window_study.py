"""Synthetic window counter protocol. No graphics device or recording is needed."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from ReadWindowStudy import windows  # noqa: E402


def sample(ms, n, extra=True, both=True, overflow=0):
    # Exercise the actual writer's field count, separators and names.
    source = (ROOT / "tests" / "MapStudy.h").read_text(encoding="utf8")
    fmt = source.split("const auto result=std::fprintf(fp,", 1)[1].split("now,v.frames", 1)[0]
    line = "".join(re.findall('"([^"]*)"', fmt)).replace("\\n", "\n").replace("%llu", "%d")
    x, pair = n * int(extra), n * int(extra and both)
    return (line % (ms, n, n * 8, n * 5, n * 5, n * 5, n * 5, n * 5, x * 5, x, x, x * 500,
                    0, 0, 0, overflow, x, 0, 0, 512, 128, n, n, n, x, pair, pair, n, 1821, 1821)).encode()


class Study(unittest.TestCase):
    def test_reader(self):
        raw = b"".join(sample(500 * i, i) for i in range(6))
        result = windows(raw, start=0.5, end=2.0)
        self.assertEqual(result["longest_consecutive_reporting_ms"], 1500)
        self.assertEqual(result["delta"]["extra_r"], 3)
        self.assertIsNone(result["first_empty_gate"])
        self.assertFalse(result["cautions"])

    def test_local_only_or_one_eye_cannot_pass(self):
        for extra, both in [(False, True), (True, False)]:
            trace = sample(0, 0) + sample(500, 1, extra, both)
            result = windows(trace)
            self.assertIn("no_matching_menu_pair", result["cautions"])
            self.assertEqual(result["longest_consecutive_reporting_ms"], 0)

    def test_overflow_or_gap_breaks_interval(self):
        trace = sample(0, 0) + sample(500, 1) + sample(1000, 2, overflow=1) + sample(3000, 3, overflow=1)
        result = windows(trace)
        self.assertEqual(result["longest_consecutive_reporting_ms"], 500)
        self.assertIn("overflow", result["cautions"])

    def test_reject_invalid_input(self):
        a, b = sample(0, 0), sample(500, 1)
        for trace in (a, b + a, a + b[:-1], a + b + b"other content\n", b + sample(1000, 0),
                      a + b.replace(b"matrix 5", b"matrix 0"), a + b * 601):
            with self.assertRaises(ValueError):
                windows(trace)


if __name__ == "__main__":
    unittest.main()
