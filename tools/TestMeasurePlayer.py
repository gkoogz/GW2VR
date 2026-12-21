import unittest

from MeasurePlayer import windows, summarize


TAG = "2026-01-01 [GW2 VR] [INFO] "
WORLD = TAG + ("Stereo window 1. Intervals 400, fresh 90, period 12.50 to 12.50 ms, "
               "changes 0, elapsed 5000.00 ms, p95 13 ms.")
PLAYER = TAG + ("Actor 1. Pairs 400. Near draws / fresh 4000/3000. Joined pairs 390. "
                "Parts / streamed / animated / retained 3900/1170/3100/100. "
                "Changes / backward / mixed / eye mismatch 255/1/2/3. Oldest 78 ms.")


class MeasurePlayer(unittest.TestCase):
    def test_separate_clocks(self):
        data = summarize(list(windows([WORLD, TAG + "Travel 1.", PLAYER] * 2)))
        self.assertEqual(data["windows"], 2)
        self.assertEqual(data["stereo_pairs_per_s"], 80)
        self.assertEqual(data["full_scenes_per_s"], 18)
        self.assertEqual(data["observed_pose_changes_per_s"], 51)
        self.assertEqual(data["joined_coverage"], .975)
        self.assertEqual(data["oldest_ms"], 78)
        self.assertEqual(data["suspect_windows"], [1, 2])

    def test_no_unverified_success(self):
        self.assertEqual(summarize([])["windows"], 0)
        other = PLAYER.replace("[GW2 VR]", "[Other]")
        rows = list(windows([PLAYER, WORLD, PLAYER.replace("Actor 1", "Actor 5"), PLAYER,
                             WORLD, other, PLAYER[:-3], WORLD, PLAYER, PLAYER]))
        self.assertEqual(len(rows), 1)
        self.assertNotIn("Other", str(rows))

    def test_no_join_does_not_mean_zero_fps(self):
        blank = PLAYER.replace("390.", "0.").replace("3900/1170/3100/100", "0/0/0/0")
        blank = blank.replace("255/1/2/3", "0/0/0/0").replace("78 ms", "0 ms")
        data = summarize(list(windows([WORLD, blank])))
        self.assertIsNone(data["observed_pose_changes_per_s"])
        self.assertEqual(data["joined_coverage"], 0)
        self.assertIsNone(data["oldest_ms"])

    def test_inconsistent(self):
        for invalid in (PLAYER.replace("400.", "404."), PLAYER.replace("3900/", "6000/"),
                        PLAYER.replace("255/1/", "1/2/")):
            with self.assertRaises(ValueError):
                list(windows([WORLD, invalid]))
