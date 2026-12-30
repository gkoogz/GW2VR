import hashlib
import unittest

from SessionEvidence import (actor_check, build_check, column_check, coverage, display_plan,
                             intake_check, isolate, launch_log, schedule, source_sizes, starts,
                             eye_sizes, scale_plan, rig_check)
from IntakeTiming import keys

WORLD = b"Game phase world, was loading. Tick age 0 ms, own link 1, world drawn 1, interface drawn 1, map 375, cursor 1.\n"
TAKE = b"2026-12-30 00:43:00.100 [INFO] Timing worker. Take 1, map 375, target 375, current 1.\n"


class SessionEvidenceTest(unittest.TestCase):
    def test_display_profile_is_cross_checked(self):
        self.assertEqual(display_plan(["onetwenty-01", "onefortyfour-02"]), {1: 120, 2: 144})
        self.assertEqual(rig_check([{}], [], 1, 60, "legacy"), {})
        rows = [dict(srRig=1), dict(srRig=1)]
        self.assertEqual(rig_check(rows, ["compact-01"], 1, 60, "1099x1152"), dict(rig="compact"))
        for markers, size in [([], "1099x1152"), (["compact-01"], "1821x1821"),
                              (["compact-01","tall-01"], "1099x1152")]:
            with self.assertRaises(ValueError):
                rig_check(rows, markers, 1, 60, size)
        with self.assertRaises(ValueError):
            rig_check([rows[0], dict(srRig=0)], ["compact-01"], 1, 60, "1099x1152")

    def test_scaling_preserves_the_requested_size(self):
        self.assertEqual(scale_plan([], 60, 2), [60,60])
        plan = scale_plan(["scale100-02", "scale75-03"], [60,100,75], 3)
        log = b""
        for n, (w, h) in zip(plan, [(3036,3036),(3036,3036),(2064,2208)]):
            log += TAKE + (f"OpenXR stereo active at {w*n//100} x {h*n//100} per eye. "
                           f"Scale {n}%, texture detail 2. Recommended {w} x {h}.\n").encode()
        self.assertEqual(eye_sizes(log,plan), ["1821x1821","3036x3036","1548x1656"])
        for bad in [log.replace(b"1821", b"1820"), log.replace(b"75%",b"60%"),
                    log.replace(b"OpenXR stereo",b"OpenXR"), log+TAKE]:
            with self.assertRaises(ValueError):
                eye_sizes(bad,plan)
        for flags, n in [([],100), (["scale100-02"], [60]), (["scale55-01"],60),
                         (["scale100-01","scale50-01"],[50,60]), (["scale95-99"],[60,60]),
                         (["scale110-01"],[110,60]),([],60.0)]:
            with self.assertRaises(ValueError):
                scale_plan(flags,n,2)

    def test_each_take_requires_an_unambiguous_clock(self):
        self.assertEqual(display_plan(["worker", "eighty-02", "eighty-01"]), {1:80, 2:80})
        self.assertEqual(display_plan(["sixty-01", "seventytwo-02", "ninety-03", "hundred-04"]),
                         {1:60, 2:72, 3:90, 4:100})
        for marks in ([], ["worker"], ["sixty-01", "eighty-01"], ["ninety-01"]*2,
                      ["ninety-02"], ["sixty-1"], ["eighty-01", "eighty-07"]):
            with self.assertRaises(ValueError):
                display_plan(marks)

    def test_column_dispatches_are_observed(self):
        base = dict(s=10, colEnabled=1, colRequested=4, colIssued=3)
        end = dict(base, s=25.9, colRequested=10, colIssued=10)
        result = column_check([base, end], ["columns-02"], 2)
        self.assertEqual(result, dict(columnPolicy=True, columnRequests=6, columnDispatches=7))
        self.assertEqual(column_check([dict(s=10)], [], 1), {})
        control = dict(base, colEnabled=0, colRequested=0, colIssued=0)
        self.assertFalse(column_check([control], [], 1)["columnPolicy"])
        for rows, markers in (
                ([base, end], []),
                ([dict(base, colEnabled=0)], []),
                ([base, dict(end, colIssued=11)], ["columns-02"]),
                ([base, dict(end, colIssued=0)], ["columns-02"]),
                ([base, dict(end, colIssued=3)], ["columns-02"]),
                ([base, dict(end, s=26)], ["columns-02"]),
                ([base, dict(s=25)], ["columns-02"])):
            with self.assertRaises(ValueError):
                column_check(rows, markers, 2)

    def test_marker_retries_do_not_infer_displayed_scenes(self):
        base = dict({k: 0 for k in keys}, s=10, source=1, scene=1, inExtra=77)
        last = dict(base, s=25.98, source=3, scene=3, inMarker=1, inPossible=1, inPosts=2)
        retry = dict(last, inExtra=78)
        self.assertEqual(intake_check([base, retry], ["second-02"], 2)["extraStarts"], 1)
        self.assertEqual(intake_check([base, last], ["second-02"], 1)["extraStarts"], 0)
        self.assertEqual(intake_check([{}], [], 1), {})
        for bad in [retry, dict(last, inExtra=76), dict(last, inBusy=.5)]:
            with self.assertRaises(ValueError):
                intake_check([base, bad], [], 1)
        with self.assertRaises(ValueError):
            intake_check([{"s": 11}], ["second-01"], 1)

    def test_sampling_check_ignores_pretrial_and_eye_sizes(self):
        native = b"Starting third-person capture on map 375. Shaders 14, source 2560 x 1440.\n"
        sub = native.replace(b"2560 x 1440", b"1792 x 1008")
        xr = b"OpenXR stereo active at 1821 x 1821 per eye. Scale 60%.\n"
        second = TAKE.replace(b"Take 1", b"Take 2")
        self.assertEqual(source_sizes(sub + TAKE + native + xr + second + sub + xr, 375, 2),
                         ["2560x1440", "1792x1008"])
        self.assertEqual(source_sizes(native + TAKE + xr, 375, 1), [None])
        for bad in (native + sub, native + second, native.replace(b"375", b"1509"),
                    sub.replace(b"1792", b"0"), sub.replace(b"1008", b"32768"),
                    native + second + sub):
            with self.assertRaises(ValueError):
                source_sizes(TAKE + bad, 375, 1)
        with self.assertRaises(ValueError):
            source_sizes(TAKE + second + native, 375, 2)

    def test_count_draws_once_and_separate_unidentified_poses(self):
        row = dict(s=11, projected=True, fresh=True, pose=2, scene=12,
                   adTick=1, adRendered=3, adPlayerSplit=0)
        self.assertEqual(actor_check([dict(row, adTick=0)]), {})
        sample = actor_check([row, dict(row, fresh=False, pose=0), dict(row, pose=0, scene=14),
                              dict(row, pose=0, adRendered=0, adPlayerSplit=1), dict(row, s=26)])
        self.assertEqual(sample, dict(actorPairs=3, ungroupedPairs=2, ungroupedWithSubmissions=1,
                                      minActorSubmissions=0, splitActorPairs=1, skippedSceneIds=1,
                                      sceneRewinds=1))

    def test_schedule_matches_selected_arm(self):
        arm = ["surplus-02", "phasecapture-02"]
        row = dict(srSurplus=1, srPhase=1, srOpen=4, srOffered=2, srStarts=1)
        data = [row, dict(row, srStarts=2)]
        self.assertEqual(schedule(data, arm, 2)["phaseDeadlines"], 2)
        self.assertEqual(schedule([{}], arm, 1), {})
        cold = dict(row, srStarts=0, srOpen=0, srOffered=0)
        self.assertTrue(schedule([cold], arm, 2)["sourcePolicy"])
        for rows, take in ((data, 1), ([{}], 2), (data[::-1], 2),
                           ([dict(row, srSurplus=0, srPhase=0)], 1),
                           ([dict(row, srOffered=-1)], 2)):
            with self.assertRaises(ValueError):
                schedule(rows, arm, take)

    def test_high_supply_needs_both_guard_and_telemetry(self):
        arm = ["surplus-02", "highsupply-02"]
        row = dict(srSurplus=1, srPhase=0, srHigh=1, srOpen=3, srOffered=1, srStarts=0)
        self.assertTrue(schedule([row], arm, 2)["highSupply"])
        single = arm + ["singlelead-02"]
        self.assertTrue(schedule([dict(row, srSingleLead=1)], single, 2)["singleLead"])
        clocks = single + ["fenceclock-02", "slotbudget-02"]
        test = dict(row, srSingleLead=1, srSlotBudget=1, srFenceClock=1, srDeferred=3)
        self.assertEqual(schedule([test], clocks, 2)["deferredRefreshes"], 3)
        for wrong in (dict(test, srDeferred=2), dict(test, srSlotBudget=0), dict(test, srFenceClock=0)):
            with self.assertRaises(ValueError):
                schedule([test, wrong], clocks, 2)
        with self.assertRaises(ValueError):
            schedule([row], single, 2)
        with self.assertRaises(ValueError):
            schedule([dict(row, srSingleLead=1)], arm, 2)
        for data, markers in (([row], arm[1:]), ([row], arm[:1]),
                              ([row, dict(row, srHigh=0)], arm),
                              ([{k: v for k, v in row.items() if k != "srHigh"}], arm)):
            with self.assertRaises(ValueError):
                schedule(data, markers, 2)

    def test_display_supply_needs_explicit_policy(self):
        arm = ["surplus-02", "sustained-02", "displayrate-02"]
        row = dict(srSurplus=1, srPhase=0, srSustained=1, srDisplay=1,
                   srOpen=3, srOffered=1, srStarts=0)
        self.assertTrue(schedule([row], arm, 2)["displayPolicy"])
        for marks in (arm[:2], arm[1:], arm[::2], arm+["highsupply-02"]):
            with self.assertRaises(ValueError):
                schedule([row], marks, 2)
        with self.assertRaises(ValueError):
            schedule([row, dict(row, srDisplay=0)], arm, 2)

    def test_sustained_supply_is_distinct_from_low_ratio(self):
        arm = ["surplus-02", "sustained-02"]
        row = dict(srSurplus=1, srPhase=0, srHigh=0, srSustained=1, srOpen=3, srOffered=1, srStarts=0)
        self.assertTrue(schedule([row], arm, 2)["sustained"])
        for markers in (arm[1:], arm[:1], arm+["highsupply-02"]):
            with self.assertRaises(ValueError):
                schedule([row], markers, 2)
        with self.assertRaises(ValueError):
            schedule([row, dict(row, srSustained=0)], arm, 2)

    def test_worker_options_measured_per_take(self):
        plan = ["turnrest-01", "nearbuild-01", "fitbuild-01", "widebuild-02", "fitbuild-02"]
        row = dict(inSettleMs=500, marginMs=5, fitBuild=1)
        self.assertEqual(build_check([row], plan, 1), row)
        other = dict(row, inSettleMs=250, marginMs=7)
        self.assertEqual(build_check([other], plan, 2), other)
        for bad in [dict(row, marginMs=7), dict(row, inSettleMs=250),
                    dict(row, fitBuild=0), dict(inSettleMs=500, marginMs=5), {}]:
            with self.subTest(row=bad), self.assertRaises(ValueError):
                build_check([row, bad], plan, 1)
        for invalid in (plan[1:], plan[:2], plan+["closebuild-01"], ["fitbuild-01"],
                        ["widebuild-01"]):
            with self.assertRaises(ValueError):
                build_check([row], invalid, 1)

    def test_worker_controls_distinguish_old_hosts(self):
        self.assertEqual(build_check([{}], [], 1), {})
        row = dict(inSettleMs=250, marginMs=0)
        self.assertEqual(build_check([row], [], 1), row)
        with self.assertRaises(ValueError):
            build_check([row, {}], [], 1)
        with self.assertRaises(ValueError):
            build_check([{}], ["turnrest-01"], 1)

    def test_old_launch_cannot_supply_map(self):
        prefix = WORLD + TAKE
        meta = dict(previousLogBytes=len(prefix), previousLogSha256=hashlib.sha256(prefix).hexdigest().upper())
        with self.assertRaises(ValueError):
            starts(isolate(prefix + TAKE, meta), 375)
        self.assertEqual(starts(isolate(prefix + WORLD + TAKE, meta), 375), ["2026-12-30 00:43:00.100"])

    def test_rotated_log(self):
        meta = dict(previousLogBytes=5, previousLogSha256=hashlib.sha256(b"hello").hexdigest())
        for s in (b"he", b"HELLO" + WORLD + TAKE):
            with self.assertRaises(ValueError):
                isolate(s, meta)

    def test_single_rollover_preserves_launch_boundary(self):
        prefix = b"." * (5 * 1024 * 1024)
        m = dict(previousLogBytes=len(prefix), previousLogSha256=hashlib.sha256(prefix).hexdigest())
        prev = prefix + WORLD + TAKE
        next_line = TAKE.replace(b"00:43", b"00:44")
        self.assertEqual(launch_log(next_line, m, prev), WORLD + TAKE + next_line)
        self.assertEqual(launch_log(prev, m), WORLD + TAKE)
        for a, b in ((prev[:-1], next_line), (prev, b""), (prev, b"old"),
                     (prev, TAKE.replace(b"00:43", b"00:42")), (b"a" + prev, next_line),
                     (TAKE, next_line)):
            with self.assertRaises(ValueError):
                launch_log(b, m, a)

    def test_transit(self):
        transit = WORLD.replace(b"375", b"1509")
        sequence = transit + b"Game phase loading, was world.\n" + WORLD + TAKE
        self.assertEqual(len(starts(sequence, 375)), 1)
        with self.assertRaises(ValueError):
            starts(transit + TAKE, 375)
        with self.assertRaises(ValueError):
            starts(WORLD + TAKE + transit, 375)

    def test_coverage_counts_only_submitted_views(self):
        sample = dict(projected=1, outside=5, interior=1)
        no_sample = dict(projected=0, outside=4, interior=2)
        self.assertEqual(coverage([sample, no_sample, dict(sample, outside=0, interior=0)]),
                         dict(sampledRays=4096, outsideRays=5, interiorRays=1, edgeFrames=1))
        for rows in ([no_sample], [dict(sample, outside=0)], [dict(sample, outside=2049)]):
            with self.assertRaises(ValueError):
                coverage(rows)

    def test_current_and_order(self):
        for bad in (TAKE.replace(b"current 1", b"current 0"), TAKE.replace(b"target 375", b"target 1509"),
                    TAKE.replace(b"map 375", b"map 1509"), TAKE.replace(b"Take 1", b"Take 2"), TAKE + TAKE):
            with self.assertRaises(ValueError):
                starts(WORLD + bad, 375)
        with self.assertRaises(ValueError):
            starts(WORLD + b"Game phase loading, was world.\n" + TAKE, 375)
