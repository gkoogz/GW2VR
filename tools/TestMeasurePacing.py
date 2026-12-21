import json
import unittest
from MeasurePacing import report


def entry(clock, body):
    return f"2026-12-21 {clock}  [GW2 VR]           [INFO]      {body}\n"


def resolution(clock, side):
    return entry(clock, f"OpenXR stereo active at {side} x {side} per eye. Scale 65%, texture detail 2.")


def pair(clock, number, count=400, samples=40, gpu=5, submit=9):
    return [
        entry(clock, f"Stereo window {number}. Intervals {count}, fresh 100, period 12.50 to 25.00 ms, "
              "changes 3, elapsed 5000.0 ms, p95 18 ms, peak 29.11 ms, over two periods 1, "
              "with fresh 0, prediction gaps 1. World age mean 92.4 peak 110.1 ms, longest refresh 81.2 ms."),
        entry(clock, f"Stereo work {number}. Worker peak ms prepare 1.22 eyes 8.11 submission {submit}. "
              f"Over period 9, with fresh 1. GPU eye spans {samples}, mean {gpu} peak 8 ms, over period 0.")
    ]


class MeasurePacingTests(unittest.TestCase):
    def test_changes_do_not_mix_scales(self):
        data = [resolution("07:12:11.10", 1973), *pair("07:12:17.40", 1),
                resolution("07:12:21.760", 2160), *pair("07:12:22.40", 2),
                *pair("07:12:27.40", 3, 360), *pair("07:12:32.40", 4, 350, 10, 9)]
        r = report(data, detail=True)
        self.assertEqual(4, r["windows"])
        self.assertEqual(1, r["sizes"]["transition_or_unknown"]["windows"])
        self.assertEqual(80., r["sizes"]["1973x1973"]["submissions_per_s"])
        self.assertEqual(71., r["sizes"]["2160x2160"]["submissions_per_s"])
        self.assertEqual(5.8, r["sizes"]["2160x2160"]["sampled_gpu_mean_ms"])
        self.assertTrue(r["detail"][0]["end"].endswith(".040"))
        self.assertNotIn("other_windows", r)

    def test_events_are_same_date_bounded_and_deduplicated(self):
        data = [*pair("07:15:42.608", 39, 332, 48, 5, 143),
                *pair("07:15:47.603", 40, 310, 44, 5, 126),
                *pair("07:15:52.608", 41), "sensitive unrelated data"]
        def timeout(t):
            return f"Mon Dec {t} [Warning] - [Compositor] AcquireSync FAILED with WAIT_TIMEOUT"
        comp = [timeout("20 2026 07:15:38.240"), timeout("21 2026 07:15:42.606"),
                timeout("21 2026 07:15:37.607"), timeout("21 2026 07:15:52.608"),
                "Mon Dec 21 2026 07:15:42.607 [Warning] - WaitForAcquire timed out (FAILED)"]
        server = ["Mon Dec 21 2026 07:15:46.205 [Info] - vrlink: SVLFEC::ReportStreamReset() (private)"]
        r = report(data, comp, server, True)
        self.assertEqual({"sync_timeouts": 1, "stream_resets": 1}, r["steamvr_events_in_reported_intervals"])
        self.assertEqual(2, r["windows_overlapping_events"])
        self.assertEqual(143, r["overlap"]["worst_ms"]["submit_ms"])
        self.assertEqual(9, r["other_windows"]["worst_ms"]["submit_ms"])
        self.assertNotIn("sensitive", json.dumps(r))
        self.assertNotIn("private", json.dumps(r))

    def test_require_matching_worker_and_valid_counts(self):
        first = pair("07:15:42.608", 39)
        wrong = pair("07:15:42.608", 40)
        later = pair("07:15:47.603", 39)
        self.assertEqual(0, report([first[0], wrong[1], first[0], later[1], later[0]])["windows"])
        with self.assertRaises(ValueError):
            report(pair("07:15:42.608", 39, 300, 301))
        r = report(pair("07:15:42.608", 39, samples=0), server=[])
        self.assertIsNone(r["other_windows"]["sampled_gpu_mean_ms"])
        self.assertIsNone(r["other_windows"]["worst_ms"]["gpu_peak_ms"])
        self.assertIsNone(r["steamvr_events_in_reported_intervals"]["stream_resets"])
        self.assertNotIn("sync_timeouts", r["steamvr_events_in_reported_intervals"])
        self.assertNotIn("overlap", r)

    def test_rotated_and_partial_steam_logs(self):
        data = [*pair("07:15:42.608", 39), *pair("07:15:47.608", 40)]
        server = ["Mon Dec 20 2026 07:15:42.607 [Info] - vrlink: SVLFEC::ReportStreamReset()",
                  "Mon Nul 21 2026 07:15:42.607 [Info] - other"]
        comp = ["Mon Dec 21 2026 07:15:40.000 [Info] - start",
                "Mon Dec 21 2026 07:15:49.000 [Info] - end"]
        r = report(data, comp, server)
        self.assertEqual({"sync_timeouts": 0, "stream_resets": None}, r["steamvr_events_in_reported_intervals"])
        spans = r["windows_in_steamvr_log_span"]
        self.assertEqual({"overlap": 2, "full": 1}, spans["sync_timeouts"])
        self.assertEqual({"overlap": 0, "full": 0}, spans["stream_resets"])

    def test_scene_age_uses_stereo_intervals_and_skips_older_reports(self):
        data = [*pair("07:15:42.608", 39), *pair("07:15:47.608", 40, 100),
                *pair("07:15:52.608", 41)]
        data[2] = data[2].replace("92.4", "102.4")
        data[4] = data[4].split(" World age")[0]
        r = report(data)["sizes"]["transition_or_unknown"]
        self.assertEqual(900, r["intervals"])
        self.assertEqual(500, r["scene_age_intervals"])
        self.assertEqual(94.4, r["mean_scene_age_ms"])
        self.assertEqual(81.2, r["worst_ms"]["refresh_gap_ms"])
