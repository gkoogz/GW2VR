import unittest

from MeasurePlayer import windows, summarize, movement_limits


TAG = "2026-01-01 [GW2 VR] [INFO] "
WORLD = TAG + ("Stereo window 1. Intervals 400, fresh 90, period 12.50 to 12.50 ms, "
               "changes 0, elapsed 5000.00 ms, p95 13 ms.")
PLAYER = TAG + ("Actor 1. Pairs 400. Near draws / fresh 4000/3000. Joined pairs 390. "
                "Parts / streamed / animated / retained 3900/1170/3100/100. "
                "Changes / backward / mixed / eye mismatch 255/1/2/3. Oldest 78 ms.")
TRAVEL = TAG + ("Travel 1. Moving / measured / aligned / step corrections / declined. "
                "Scenes 0/0/0/0/0, poses 4/4/1/3/0. Fresh poses on older scenes 31. "
                "Partial updates kept 20 bindings. Fractional steps / previous camera. "
                "Scenes 0/0, poses 3/0. Withheld 8.")


class MeasurePlayer(unittest.TestCase):
    def test_scenery_independent_eyes(self):
        good = PLAYER.replace("255/1/2/3", "255/0/0/0")
        line = TAG + ("Retained scenery 1. Candidate / bounded / skipped draws L 7/5/2 R 7/5/0. "
                      "Skipped / candidate indices L 5000000000/10000000000 R 0/10000000000.")
        rows = list(windows([WORLD, line, line, good, WORLD, line.replace("scenery 1", "scenery 9"), good]))
        result = summarize(rows)
        self.assertEqual(result["suspect_windows"], [])
        metrics = result["inputs"]["scenery"]
        self.assertEqual(metrics["reporting_windows"], 1)
        self.assertEqual(metrics["left_skipped_fraction"], .5)
        self.assertEqual(metrics["right_skipped_fraction"], 0)
        self.assertNotIn("scenery", summarize(rows[1:])["inputs"])
        for change in ("7/5/6", "7/8/1", "7/5/0"):
            with self.assertRaises(ValueError):
                list(windows([WORLD, line.replace("7/5/2", change), good]))

    def test_query_snapshot(self):
        report = TAG + ("GPU query totals 1. Submitted 32, delivered 30, pending frequency / stamp polls 0/63, "
                        "disjoint / old / invalid / failed 0/1/0/0.")
        second = report.replace("totals 1.", "totals 2.").replace("delivered 30", "delivered 31")
        rows = list(windows([WORLD, report, report, PLAYER, WORLD.replace("window 1", "window 2"), second,
                             PLAYER.replace("Actor 1", "Actor 2")]))
        self.assertEqual(summarize(rows)["inputs"]["latest_gpu_queries"],
                         dict(submitted=32, delivered=31, waiting_clock=0, waiting_stamp=63,
                              disjoint=0, old=1, invalid=0, failed=0))
        self.assertNotIn("latest_gpu_queries", summarize(rows + list(windows([WORLD, second, PLAYER])))["inputs"])
        self.assertEqual(summarize(rows[::-1])["inputs"]["latest_gpu_queries"]["delivered"], 30)

    def test_query_errors(self):
        report = TAG + ("GPU query totals 1. Submitted 0, delivered 0, pending frequency / stamp polls 0/0, "
                        "disjoint / old / invalid / failed 0/0/0/1.")
        rows = list(windows([WORLD, report, PLAYER]))
        self.assertEqual(rows[0]["gpu_queries"]["failed"], 1)
        for line in [report.replace("delivered 0", "delivered 1"), report.replace("Submitted 0", "Submitted 3")]:
            with self.assertRaises(ValueError):
                list(windows([WORLD, line, PLAYER]))

    def test_movement_limits(self):
        body = PLAYER.replace("255/1/2/3", "25/0/0/0")
        posts = TAG + ("Game posts 1. Intervals 131 in 5240.00 ms. Longest 299.40 ms. "
                       "Gaps reaching 100 / 200 ms 3/1.")
        cadence = TAG + ("Player cadence 1. Continuous intervals / changes 389/100. "
                         "Holds reaching 100 / 200 ms 1/1. Longest 302.00 ms. "
                         "Early builds 2, peak launch 1.50 ms. "
                         "In longest hold, repeated pairs 4, peak pair gap 145.00 ms.")
        idle = TRAVEL.replace("poses 4/4/1/3/0", "poses 0/0/0/0/0")
        rows = list(windows([WORLD, body, idle, WORLD, posts, body, TRAVEL, WORLD, cadence,
                             body.replace("25/0/0/0", "100/0/0/0"), TRAVEL, WORLD, PLAYER, TRAVEL]))
        limits = movement_limits(rows)
        self.assertEqual(limits["movement_windows"], 3)
        self.assertEqual(limits["comparable_windows"], 2)
        self.assertEqual(limits["at_most_five_changes_per_s"], 1)
        self.assertEqual(limits["of_those_stereo_above_five"], 1)
        slow = limits["slowest"]
        self.assertEqual((slow["window"], slow["serial"], slow["pose_per_s"]), (2, 1, 5))
        self.assertEqual((slow["stereo_per_s"], slow["game_posts_per_s"]), (80, 25))
        self.assertIsNone(slow["longest_hold_ms"])
        self.assertEqual(limits["holds_reaching_200_ms"], 1)
        self.assertEqual(limits["longest"]["window"], 3)
        self.assertEqual(limits["longest"]["repeated_pairs"], 4)
        self.assertEqual(limits["longest"]["peak_pair_gap_ms"], 145)
        self.assertIsNone(limits["longest"]["game_posts_per_s"])

    def test_limits_do_not_invent_measurements(self):
        body = PLAYER.replace("255/1/2/3", "25/0/0/0")
        missing = movement_limits(list(windows([WORLD, body, WORLD, PLAYER, TRAVEL])))
        self.assertIsNone(missing["slowest"])
        self.assertIsNone(missing["longest"])
        self.assertIsNone(missing["holds_reaching_200_ms"])
        self.assertEqual(missing["movement_windows"], 1)
        self.assertEqual(missing["comparable_windows"], 0)
        self.assertIsNone(movement_limits([])["slowest"])

    def test_desktop_posts_have_their_own_clock(self):
        post = TAG + ("Game posts 1. Intervals 131 in 5240.00 ms. Longest 299.40 ms. "
                      "Gaps reaching 100 / 200 ms 3/1.")
        data = summarize(list(windows([WORLD, post, PLAYER, TRAVEL, WORLD, PLAYER])))
        self.assertEqual(data["performance"]["game_posts"], {
            "windows": 1, "per_s": 25.0, "longest_ms": 299.4, "gaps_100": 3, "gaps_200": 1})
        self.assertEqual(data["by_motion"]["movement"]["game_posts"]["per_s"], 25)
        self.assertEqual(data["performance"]["stereo_per_s"], 80)
        wrong = post.replace("posts 1.", "posts 2.")
        empty = summarize(list(windows([WORLD, wrong, PLAYER])))
        self.assertIsNone(empty["performance"]["game_posts"])

    def test_invalid_desktop_clock(self):
        post = TAG + ("Game posts 1. Intervals 32 in 2300.00 ms. Longest 270.30 ms. "
                      "Gaps reaching 100 / 200 ms 6/3.")
        for bad in ["3/4", "33/0", "20/18"]:
            with self.assertRaisesRegex(ValueError, "game timing"):
                list(windows([WORLD, post.replace("6/3", bad), PLAYER]))
        with self.assertRaisesRegex(ValueError, "game timing"):
            list(windows([WORLD, post.replace("270.30", "2700.30"), PLAYER]))

    def test_late_travel_and_idle(self):
        delivered = TAG + ("Pose delivery 1. Early copies 70, preserved player updates 12, "
                           "opaque camera matches 4, joined updates on older meshes 40, single late polls 17.")
        idle = TRAVEL.replace("poses 4/4/1/3/0", "poses 0/0/0/0/0").replace("Withheld 8", "Withheld 0")
        movement = idle.replace("Scenes 0/0/0/0/0", "Scenes 3/0/0/0/0")
        wrong = TRAVEL.replace("Travel 1", "Travel 2")
        rows = list(windows([WORLD, delivered, PLAYER, TRAVEL, idle, WORLD, PLAYER, wrong,
                             WORLD, PLAYER, idle, WORLD, PLAYER, movement]))
        self.assertEqual(len(rows), 4)
        self.assertNotIn("withheld", rows[1])
        data = summarize(rows)["by_motion"]
        self.assertEqual(data["movement"]["windows"], 2)
        self.assertEqual(data["movement"]["opaque_matches"], 4)
        self.assertEqual(data["movement"]["opaque_matches_windows"], 1)
        self.assertEqual(data["movement"]["withheld"], 8)
        self.assertEqual(data["movement"]["median_changes_per_s"], 51)
        self.assertEqual(data["no_movement_recorded"]["windows"], 1)
        self.assertNotIn("opaque_matches", data["no_movement_recorded"])
        self.assertEqual(summarize(list(windows([WORLD, PLAYER])))["by_motion"], {})

    def test_resume_repeats_the_last_completed_window(self):
        group = [line.replace(" 1.", " 104.") for line in (WORLD, PLAYER, TRAVEL)]
        repeat = [line.replace("2026-01-01", "2026-01-02") for line in group]
        changed = [line.replace("Withheld 8", "Withheld 7") for line in group]
        rows = list(windows(group + repeat + changed + [WORLD, PLAYER] + group))
        self.assertEqual([r["serial"] for r in rows], [104, 104, 1, 104])
        self.assertEqual(summarize(rows)["by_motion"]["movement"]["withheld"], 23)

    def test_geometry_readback(self):
        inputs = TAG + ("Geometry inputs 1. Missing layouts 2. Ordinary placement / missing stream / "
                        "varying stream / placed 9/3/4/2. Position textures requested / staged / ready "
                        "/ over budget 4/3/2/1, 256 KiB. Placement / position draws L 4/2 R 4/2.")
        split = inputs + " Split vertex draws staged 4 L 8 R 7."
        busy = TAG + "GPU readback 1. Deferred vertex / pixel / depth / mesh / texture 2/1/3/5/9. Recovered poses shown 7."
        good = PLAYER.replace("255/1/2/3", "255/0/0/0")
        data = summarize(list(windows([WORLD, inputs, good, WORLD, split, busy, busy, good,
                                       WORLD, busy.replace("readback 1", "readback 2"), good, WORLD, inputs])))
        self.assertEqual(data["inputs"]["geometry"]["reporting_windows"], 2)
        self.assertEqual(data["inputs"]["geometry"]["position_requests"], 8)
        self.assertEqual(data["inputs"]["split"]["reporting_windows"], 1)
        self.assertEqual(data["inputs"]["split"]["left_split"], 8)
        self.assertEqual(data["inputs"]["readback"]["deferred_mesh"], 5)
        self.assertEqual(data["inputs"]["readback"]["deferred_texture"], 9)
        self.assertEqual(data["inputs"]["readback"]["recovered_poses"], 7)
        self.assertEqual(data["suspect_windows"], [2])
        self.assertEqual(summarize(list(windows([WORLD, good])))["inputs"], {})

    def test_budget_and_player_rate(self):
        work = TAG + ("Stereo work 1. Worker peak ms prepare 2.05 eyes 3.02 submission 27.00. "
                      "Over period 21, with fresh 5. GPU eye spans 10, mean 28.10 peak 52.92 ms, "
                      "over period 4. Imports 80.")
        target = TAG + ("Stereo targets 1. World 1275 x 1275, display 1821 x 1821, adaptive 1. "
                        "Lighting coverage 88.9%.")
        delivery = TAG + ("Pose delivery 1. Early copies 70, preserved player updates 12, "
                          "opaque camera matches 4, joined updates on older meshes 40, single late polls 17.")
        partial = PLAYER.replace("pairs 390", "pairs 200").replace("255/1", "155/1")
        rows = list(windows([WORLD, work, delivery, target, PLAYER,
                             WORLD, target, work.replace("10, mean 28.10", "20, mean 12.50"), partial,
                             WORLD, target.replace("targets 1", "targets 3"), PLAYER]))
        self.assertEqual(len(rows), 3)
        data = summarize(rows)
        a = data["by_target"]["1275x1275 world / 1821x1821 eye / auto"]
        self.assertEqual((a["windows"], a["gpu_samples"], a["joined_windows"]), (2, 30, 1))
        self.assertEqual(a["gpu_mean_ms"], 17.7)
        self.assertEqual(a["pose_changes_per_s"], 51)
        self.assertEqual(data["performance"]["slow_tenth_per_s"], 51)
        self.assertEqual(data["inputs"]["delivery"]["single_late"], 17)
        self.assertNotIn("target", rows[-1])
        self.assertIsNone(summarize([rows[1]])["performance"]["pose_changes_per_s"])
        for bad in [work.replace("over period 4", "over period 11"),
                    target.replace("1275 x", "2500 x"), target.replace("88.9%", "101.0%")]:
            with self.assertRaises(ValueError):
                list(windows([WORLD, bad, PLAYER]))

    def test_independent_actor_transfers(self):
        entry = TAG + "Player transfers 1. Boundary 7, early 48, live beyond ordinary table 51."
        rows = list(windows([WORLD, entry, entry, PLAYER, WORLD, entry.replace("transfers 1", "transfers 2"),
                            PLAYER, WORLD, entry.replace(" 7,", " 0,").replace(" 48,", " 0,").replace(" 51.", " 0."), PLAYER]))
        self.assertEqual(summarize(rows)["inputs"]["transfers"],
                         dict(reporting_windows=2, boundary_pose=7, early_pose=48, live_pose=51))
        self.assertNotIn("transfers", summarize(list(windows([WORLD, PLAYER])))["inputs"])

    def test_recovery_windows_are_distinct_and_optional(self):
        r = TAG + ("Player recovery 1. Compact 12, same scene beyond 240 ms 17, "
                   "first poll after readback 9.")
        rows = list(windows([WORLD, r, r, PLAYER, WORLD, r.replace("recovery 1", "recovery 9"), PLAYER]))
        self.assertEqual(summarize(rows)["inputs"]["recovery"],
                         dict(reporting_windows=1, compact=12, own_span=17, after_read=9))
        self.assertNotIn("compact", rows[-1])

    def test_player_holds(self):
        report = TAG + ("Player cadence 1. Continuous intervals / changes 389/254. "
                        "Holds reaching 100 / 200 ms 0/1. Longest 380.25 ms. "
                        "Early builds 20, peak launch 1.15 ms.")
        values = summarize(list(windows([WORLD, report, report, PLAYER, WORLD, PLAYER,
                                         WORLD, report.replace("cadence 1", "cadence 2"), PLAYER])))
        self.assertEqual(values["windows"], 3)
        self.assertEqual(values["cadence"], dict(windows=1, continuous=389, advances=254,
                         holds_100=0, holds_200=1, longest_ms=380.25, early_builds=20,
                         peak_launch_ms=1.15))
        self.assertEqual(summarize(list(windows([WORLD, PLAYER])))["cadence"], {})
        with self.assertRaises(ValueError):
            list(windows([WORLD, report.replace("389", "410"), PLAYER]))

    def test_pause_with_and_without_display_progress(self):
        timing = TAG + ("Player cadence 1. Continuous intervals / changes 389/254. "
                        "Holds reaching 100 / 200 ms 1/1. Longest 400.00 ms. "
                        "Early builds 10, peak launch 1.15 ms.")
        extra = " In longest hold, repeated pairs 7, peak pair gap 50.00 ms."
        displayed = timing + extra
        no_pairs = timing + " In longest hold, repeated pairs 0, peak pair gap 400.00 ms."
        group = summarize(list(windows([WORLD, no_pairs, PLAYER, WORLD, displayed, PLAYER, TRAVEL])))
        self.assertEqual(group["by_motion"]["movement"]["longest_hold_detail"],
                         dict(serial=1, repeated_pairs=7, peak_pair_gap_ms=50.))
        self.assertEqual(group["performance"]["longest_hold_detail"],
                         dict(serial=1, repeated_pairs=0, peak_pair_gap_ms=400.))
        legacy = summarize(list(windows([WORLD, timing, PLAYER])))
        self.assertIsNone(legacy["performance"]["longest_hold_detail"])
        with self.assertRaises(ValueError):
            list(windows([WORLD, displayed.replace("50.00 ms.", "500.00 ms."), PLAYER]))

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

    def test_repair_tags(self):
        recent = PLAYER.replace("255/1/2/3", "255/0/0/0")
        one = recent + " Repair tags / updates L 3100/3100 R 1550/3100."
        data = summarize(list(windows([WORLD, recent, WORLD, one])))
        self.assertEqual(data["windows"], 2)
        self.assertEqual(data["repair"]["windows"], 1)
        self.assertEqual(data["repair"]["left_fraction"], 1)
        self.assertEqual(data["repair"]["right_fraction"], .5)
        self.assertEqual(data["suspect_windows"], [2])
        self.assertIsNone(summarize(list(windows([WORLD, PLAYER])))["repair"]["left_fraction"])
        with self.assertRaises(ValueError):
            list(windows([WORLD, one.replace("1550/", "4000/")]))
