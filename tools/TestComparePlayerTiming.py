import unittest
import subprocess
import tempfile
from pathlib import Path
from unittest.mock import patch

import ComparePlayerTiming as bench


REPORT = """Actor pipeline posts 171 ready 20 recognized 20 both 20 updated 20. Pairs 90 joined 90, parts 180 streamed 90 animated 170, changes 68, mixed 0 unequal 0, backward 0, full scenes 20, duration 5010.0 ms.
Repair tags / updates L 170/170 R 170/170.
Continuous 90 changes 68 longest 234.10 ms. Holds reaching 100/200 ms 4/1. Early copies 65.
"""
TRANSFER = "Player transfers. Boundary 6, early 18, live beyond ordinary table 9.\n"


def log(transfers=True):
    section = REPORT + (TRANSFER if transfers else "")
    return section + section.replace("234.10", "221.50") + bench.SUCCESS + "\nstatus=0\n"


class ComparePlayerTimingTest(unittest.TestCase):
    def test_old_and_new(self):
        before = bench.parse(log(False), 0, 190, 120, "old")
        after = bench.parse(log().replace("\n", "\r\n"), 2, 70, 48, "new")
        self.assertEqual(before["early"], "")
        self.assertEqual(after["early"], 18)
        self.assertEqual(after["startup_ms"], 234.1)
        self.assertEqual(after["longest_ms"], 221.5)
        self.assertEqual(after["run"], 3)
        self.assertEqual(len(bench.to_csv([before, after]).splitlines()), 3)

    def test_reject_bad_pairs_or_logs(self):
        for changed in (log(False), log().replace("=0", "=1"), log().replace("90 joined", "91 joined"),
                        log().replace("R 170/170", "R 0/170"), log().replace("mixed 0", "mixed 1"),
                        log().replace("backward 0", "backward 1"), log().replace("unequal 0", "unequal 1"),
                        log().replace("180 streamed", "179 streamed"), log().replace("5010.0", "490.0"),
                        log().replace(REPORT, "", 1), log().replace(bench.SUCCESS, "FAIL: unverified")):
            with self.assertRaises(ValueError):
                bench.parse(changed, 0, 190, 120, "new")

    def test_only_a_measured_stall_is_retained_in_the_control(self):
        raw = log(False).replace(bench.SUCCESS, "FAIL: Missing strafe or displaced camera samples")
        raw = raw.replace("status=0", "status=1")
        raw = raw.replace("Actor pipeline", "Strafe. Shifted 62 of 140 posts. Motion 0,\nActor pipeline")
        with self.assertRaises(ValueError):
            bench.parse(raw, 0, 450, 120, "old")
        raw = raw.replace("animated 170", "animated 0").replace("170/170", "0/0")
        self.assertEqual(bench.parse(raw, 0, 450, 120, "old")["stalled"], 1)
        with self.assertRaises(ValueError):
            bench.parse(raw, 0, 450, 120, "new")

    def test_rates_use_elapsed_time(self):
        row = bench.parse(log(), 0, 190, 120, "new")
        summary = bench.totals([row, dict(row, elapsed_ms=6000, changes=11, longest_ms=291)])
        self.assertAlmostEqual(summary["changes_per_s"], 79 / 11.01)
        self.assertEqual(summary["h100"], 8)
        self.assertEqual(summary["h200"], 2)
        self.assertEqual(summary["longest_ms"], 291)

    def test_reverse_order_and_warp_only(self):
        plan = list(bench.plan(2))
        self.assertEqual(len(plan), 4 * len(bench.PROFILES))
        self.assertEqual([v[3] for v in plan[:4]], ["old", "new", "new", "old"])
        for i in range(len(plan)//2):
            self.assertNotEqual(plan[i][3], plan[i + len(plan)//2][3])
        for scene, pose in bench.PROFILES:
            self.assertEqual(bench.arguments(scene, pose)[0], "--warp")

    def test_separate_error_stream_and_partial_actors(self):
        # Failures from the unbuffered stream cannot corrupt an actor line.
        output = log(False).split(bench.SUCCESS)[0].replace("animated 170", "animated 0")
        output = output.replace("170/170", "0/0").replace(
            "Actor pipeline", "Strafe. Shifted 62 of 140 posts. Motion 0,\nActor pipeline")

        def run(cmd, stdout, stderr, timeout):
            self.assertEqual(cmd[1], "--warp")
            self.assertEqual(stderr, subprocess.PIPE)
            stdout.write(output.encode())
            return subprocess.CompletedProcess(cmd, 1, stderr=b"FAIL: Missing strafe or displaced camera samples")

        with tempfile.TemporaryDirectory() as tmp, patch.object(bench.subprocess, "run", run):
            first = next(bench.compare(Path(tmp) / "logs", 1, {"old": Path("before")}))
            self.assertTrue(first["stalled"])
        for count in (169, 182):
            with self.assertRaises(ValueError):
                bench.parse(log().replace("170", str(count)), 0, 68, 31, "new")

    def test_layered_outfit_matches_sizes_and_all_parts(self):
        fixture = "Character fixture. Parts 11, streamed 4, vertex bytes 335664.\n"
        text = fixture + log().replace("parts 180 streamed 90", "parts 990 streamed 360").replace("170", "935")
        self.assertEqual(bench.parse(text, 1, 68, 31, "new", "layered")["parts"], 990)
        for bad in (text.replace("335664", "335663"), text.replace("streamed 360", "streamed 359"),
                    text.replace("parts 990", "parts 989"), text[len(fixture):], log()):
            with self.assertRaises(ValueError):
                bench.parse(bad, 1, 68, 31, "new", "layered")
        with self.assertRaises(ValueError):
            bench.parse(text, 1, 68, 31, "old", "heavy")

    def test_heavy_fixture(self):
        text = "Character fixture. Parts 18, streamed 5, vertex bytes 497280.\n" + log(False)
        text = text.replace("parts 180 streamed 90", "parts 1620 streamed 450").replace("170", "1530")
        self.assertEqual(bench.parse(text, 0, 68, 31, "old", "heavy")["streamed"], 450)
        for name in ("layered", "heavy"):
            plan = list(bench.plan(2, name))
            self.assertEqual(len(plan), 4 * len(bench.OUTFIT_PROFILES))
            self.assertEqual(bench.arguments(0, 0, name), ["--warp", "--strafe-" + name, "0", "0"])

    def test_baseline_missed_shift_with_other_poses(self):
        line = "Strafe. Shifted 85 of 127 posts. Motion 1, previous 0, opaque 0, withheld 0.\n"
        failed = log(False).replace("Actor pipeline", line + "Actor pipeline").replace(
            bench.SUCCESS, "FAIL: Verified pose dropped on a camera change").replace("status=0", "status=1")
        record = bench.parse(failed, 3, 450, 120, "old")
        self.assertEqual((record["stalled"], record["missed_shift"], record["animated"]), (0, 1, 170))
        for bad in (failed.replace("opaque 0", "opaque 1"), failed.replace("Motion 1", "Motion 0"),
                    failed.replace("withheld 0", "withheld 1"), failed.replace("Shifted 85", "Shifted 0"),
                    failed.replace("joined 90", "joined 89"), failed.replace("camera change", "camera change!"),
                    failed.replace(line, "", 1), failed.replace("unequal 0", "unequal 1")):
            with self.assertRaises(ValueError):
                bench.parse(bad, 3, 450, 120, "old")
        with self.assertRaises(ValueError):
            bench.parse(failed.replace("Continuous", TRANSFER + "Continuous"), 3, 450, 120, "new")
