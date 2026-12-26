"""Synthetic cases for the local log reader. No game files needed."""
import tempfile
from pathlib import Path
import unittest

from RecoveryReport import read, records


def line(at, body):
    return f"2026-01-01 00:00:{at:02d}.332  [GW2 VR]           [INFO]      {body}\n"


def header(version):
    return line(0, f"GW2VR {version} starts on its own.").replace("[GW2 VR]", "[Host]")


def retry(at, fitted=0, changed=240):
    return line(at, f"Geometry retrying empty frame 501. no matched projections, eligible 300, "
                    f"fitted {fitted}, projection changes {changed}. Imported 500, displayed 498.")


class Recovery(unittest.TestCase):
    def test_two_failures_before_old_limit(self):
        report, = read([header("0.9.51.9"), retry(2), retry(15),
                        line(17, "VR capture stopped. test. Shaders 3500, markers 1."),
                        line(18, "Starting third-person capture on map 25. Shaders 4096, layout hook 1."),
                        retry(20), retry(22, 2), retry(24, 0, 0),
                        line(28, "Starting third-person capture on map 26. Shaders 4201, layout hook 1."),
                        line(30, "Geometry acknowledged 2. published, eligible 11.")])
        self.assertEqual([(r.attempts, r.lens) for r in report.failures], [(2, 2), (3, 1)])
        self.assertEqual([t for t, v in report.events if "cutoff" in str(v)], [28000])
        self.assertEqual(report.max_calls, 4201)
        self.assertFalse(report.waiting)

    def test_directory_and_camera_boundaries(self):
        stats = ("Programs 7. VS creation calls 5012, distinct vertex / pixel / layout 1001/2002/301, "
                 "shared bindings 693, storage 20.6 MiB, refused ")
        report, = read([header("0.9.51.11"), retry(1),
                        line(2, "Geometry waiting for stable projection 510. refit"), retry(3),
                        line(4, "Geometry acknowledged 511. published, eligible 8."), retry(5),
                        line(6, stats+"2."), line(7, "Stereo window 4. Intervals 140, fresh 118."),
                        line(8, stats+"0."), line(9, "Depth fallback. No view. Shaders 5012, markers 55.")])
        self.assertEqual(len(report.failures), 3)
        self.assertEqual(report.windows, 1)
        self.assertEqual(report.max_refused, 2)
        self.assertEqual(report.programs[1:4], ("1001", "2002", "301"))
        self.assertNotIn("cutoff", " ".join(report.describe()))

    def test_relative_time_and_no_raw_text(self):
        lines = [header("0.9.51.11"), line(2, "Unrelated PRIVATE notes"),
                 line(3, "Render state depth (parked), selected Depth, paused 0. Head requested 0, active 1, "
                         "failed 0. Early 1, lanes 2. GPU 1, scenery 1 (768 MiB), poses 0, edges 1, pace 2, "
                         "light 2, effects 1, detail 2. PRIVATE"),
                 line(4, "VR capture stopped. PRIVATE Shaders 302, markers 27.")]
        report, = read(lines)
        text = "\n".join(report.describe())
        self.assertIn("3.00 s  depth (parked)", text)
        self.assertIn("head requested/active/failed 0/1/0", text)
        self.assertNotIn("PRIVATE", text)
        self.assertNotIn("2026", text)
        self.assertIn("refusals unknown", text)

    def test_rotation_missing_start_and_relaunch(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root/"GW2VR.2.log").write_text(retry(1), encoding="utf-8-sig")
            (root/"GW2VR.1.log").write_text(retry(2)+header("0.9.51.10")+retry(3), encoding="utf-8")
            (root/"GW2VR.log").write_text(retry(4)+header("0.9.51.11")+"truncated", encoding="utf-8")
            a, b, c = read(records([root]))
        self.assertIn("unknown", a.version)
        self.assertEqual(a.failures[0].attempts, 2)
        self.assertEqual(b.failures[0].attempts, 2)
        self.assertIsNone(c.max_calls)
        self.assertEqual(c.failures, [])


if __name__ == "__main__":
    unittest.main()
