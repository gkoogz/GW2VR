import unittest

from PlaytestTiming import latest, launches


START = "GW2VR 0.9.51.26 starts on its own."
WORLD = "Game phase world, was loading. Tick age 0 ms, own link 1, world drawn 1."
VIEW = ("Render state fixed, selected True VR Fixed, paused 0. Head requested 1, active 1, "
        "failed 0. Early 1, lanes 2. GPU 1, scenery 1 (768 MiB), poses 1, edges 1, "
        "pace 2, light 2, effects 1, detail 2.")
SIZE = "OpenXR stereo active at 1000 x 1000 per eye. Scale 60%."
SETUP = [(0, msg) for msg in (START, WORLD, VIEW, SIZE)]
MEM = "VR resources (MiB). Process private 7834, adapter local 6013 / budget 19652,"


def xr(seconds, frames=900, submitted=900, pixels=1800000000):
    return (f"XR totals at {seconds*1000} ms. Nonempty frames {frames}, "
            f"projection pairs {submitted}, both-eye pixels {pixels}.")


def scene(n):
    return f"Geometry {n}. Eligible 224, unfamiliar 2, staged 128, inputs 225."

def paired(i, eye="900x850", span=30, interval=60, period=11.11):
    t=10*i+1
    world=(f"World totals at {t*1000} ms. Views {900*i}, fresh {180*i}, scenes {120*i}, "
           f"age sum {90000*i} ms, eased 0/{900*i}, missed {7*i}. Worker 1, eye {eye}, "
           f"period {period:.2f}, span {span:.2f}, cost fraction 0.560, interval {interval:.2f}, "
           "latency 42.52, warp 1.01 ms.")
    return [(t,xr(t,i*900,i*900,i*1800000000)),(t,world)]


def parse(events, read=latest):
    lines = [f"2026-11-09 14:03:{t:02}.000  [GW2 VR] [INFO]   {body}\n" for t, body in events]
    return read(lines)


class PlaytestTimingTest(unittest.TestCase):
    def test_cadence_preserves_only_valid_observations(self):
        current = parse(SETUP+paired(0)+paired(1)+paired(2,period=22.22)+paired(3,period=22.22))
        self.assertEqual([s["intervals"] for s in current.summary()["segments"]], [1,1])
        samples = current.cadence()["intervals"]
        self.assertEqual([r["changed"] for r in samples], [False,True,False])
        self.assertEqual([r["periodEndMs"] for r in samples], [11.11,22.22,22.22])
        self.assertEqual([sum(r[key] for r in samples) for key in ("elapsedMs","projections","fresh","scenes")],
                         [30000,2700,540,360])
        missing = paired(1,period=22.22)
        for bad in [missing[1:], [(11,xr(11,pixels=7)),missing[1]],
                    [missing[0],(11,missing[1][1].replace("fresh 180","fresh 990"))],
                    paired(1,period=22.22,eye="700x600")]:
            self.assertFalse(parse(SETUP+paired(0)+bad).cadence()["intervals"])

    def test_cadence_never_crosses_menu_focus_or_world_transitions(self):
        out = "Guild Wars 2 is in the background."
        back = "Focus returned after 7 s."
        for msg in (out, back, VIEW, WORLD, "Game phase map, was world."):
            self.assertFalse(parse(SETUP+paired(0)+[(4,msg)]+paired(1,period=22.22)).cadence()["intervals"])
        s = parse(SETUP+paired(0)+[(5,out)]+paired(1)+paired(2)+[(23,back)]+paired(3)+paired(4))
        self.assertEqual([r["endMs"] for r in s.exposures], [41000])

    def test_cadence_checks_held_loading_image_counter_when_provided(self):
        def sample(i, n):
            ((at,row),world) = paired(i)
            return [(at,row+f" Camera blending on. Menu and travel pairs {n}."),world]
        plain = parse(SETUP+paired(0)+paired(1)+paired(2)+paired(3))
        self.assertNotIn("menuAndTravelCuts",plain.cadence())
        current = parse(SETUP+sample(0,10)+sample(1,10)+sample(2,35)+sample(3,35))
        self.assertEqual(current.summary(),plain.summary())
        self.assertEqual(current.cadence()["menuAndTravelCuts"],1)
        self.assertEqual([r["endMs"] for r in current.exposures],[11000,31000])
        for broken in (paired(1),sample(1,9)):
            self.assertFalse(parse(SETUP+sample(0,10)+broken).exposures)

    def test_windows_byte_prefix_matches_text_file(self):
        samples=SETUP+paired(0)+paired(1)
        lines=[f"2026-11-09 14:03:{t:02}.000  [GW2 VR] [INFO]   {s}\r\n" for t,s in samples]
        self.assertEqual(latest(lines).summary(),parse(samples).summary())
        self.assertEqual(len(latest(lines).summary()["segments"]),1)

    def test_groups_preserve_segmentation_and_clocks(self):
        r=parse(SETUP + paired(0) + paired(1) + [(12, "private detail")] +
                paired(2,span=10,interval=40) + [(22, WORLD)] + paired(3) + paired(4))
        summary=r.summary()
        self.assertNotIn("private detail",str(summary))
        self.assertNotIn("2026",str(summary))
        a,b=summary["segments"]
        self.assertEqual(a["intervals"],2)
        self.assertEqual(a["fullyEased"],2)
        self.assertEqual(a["observedMs"],20000)
        self.assertEqual(a["missedSteps"],14)
        self.assertEqual(a["intervalToSpan"],[2,3,4])
        self.assertEqual(a["projectionsPerSec"],[90,90,90])
        self.assertEqual(a["freshPerSec"],[18,18,18])
        self.assertEqual(a["scenesPerSec"],[12,12,12])
        self.assertEqual((b["intervals"],b["xrEye"],b["worldEye"]),(1,(1000,1000),(900,850)))

    def test_worker_resizes_and_rate_changes(self):
        r=parse(SETUP+paired(0)+paired(1)+paired(2,eye="860x740")+
                paired(3,eye="860x740",period=11.2)+paired(4,eye="860x740",period=11.2,span=0))
        summary=r.summary()
        self.assertEqual(summary["mixedIntervals"],2)
        a,b=summary["segments"]
        self.assertEqual((a["intervals"],b["intervals"]),(1,1))
        self.assertEqual(b["worldEye"],(860,740))
        self.assertIsNone(b["intervalToSpan"])
        self.assertEqual(b["ratios"],0)

    def test_unsupported_endpoints_do_not_bridge_earlier_segments(self):
        for bad in ([(21,xr(21,1800,1800,123))],paired(2)[:1],[]):
            r=parse(SETUP+paired(0)+paired(1)+bad+paired(3)+paired(4))
            self.assertEqual([d["intervals"] for d in r.summary()["segments"]],[1,1])
        self.assertFalse(parse(SETUP+paired(0)+paired(1)[:1]).summary()["segments"])

    def test_distinguish_scene_draw_and_head_refresh(self):
        def data(second, views, fresh, scenes, age, light, heavy, missed):
            return (f"World totals at {second*1000} ms. Views {views}, fresh {fresh}, scenes {scenes}, "
                    f"age sum {age} ms, eased {light}/{heavy}, missed {missed}. Worker 1, eye 900x850, "
                    "period 11.11, span 36.11, cost fraction 0.560, interval 50.10, latency 42.52, warp 1.01 ms.")
        start = SETUP + [(1, xr(1, 0, 0, 0)), (1, data(1, 2, 1, 1, 900, 0, 0, 2))]
        end = data(11, 902, 201, 181, 90900, 90, 180, 7)
        trial = parse(start + [(11, xr(11)), (11, end)])
        world = trial.rows[-1]
        self.assertEqual(world[2:7], ((900, 850), "World", 10000, 18, 20))
        self.assertEqual(world[7][:4], (100, 10, 20, 5))
        self.assertIn("world/s 18.00 fresh/s 20.00", "\n".join(trial.describe()))
        for broken in (end.replace("11000 ms", "12000 ms"), end.replace("Worker 1", "Worker 0"),
                       end.replace("11.11", "8.33"), end.replace("scenes 181", "scenes 0"),
                       end.replace("eased 90", "eased 890"), end.replace("Views 902", "Views 903"),
                       end.replace("span 36.11", "span NaN"), end[:-8]):
            self.assertEqual(len(parse(start + [(11, xr(11)), (11, broken)]).rows), 1)
        self.assertEqual(len(parse(start + [(11, xr(11, pixels=1000)), (11, end)]).rows), 0)
        self.assertFalse(parse(start + [(8, "VR capture stopped."), (11, xr(11)), (11, end)]).rows)

    def test_independent_clocks_and_redaction(self):
        s = parse(SETUP + [(1, xr(1, 0, 0, 0)), (3, scene(114)), (6, "chat with private detail"),
                           (11, MEM), (11, xr(11)), (13, scene(639))])
        self.assertEqual(s.rows, [
            (11000, "fixed-thread", (1000, 1000), "XR", 10000, 90, 90, (6013, 19652)),
            (13000, "fixed-thread", (1000, 1000), "Serial", 10000, 52.5, 224, 128)])
        summary = "\n".join(s.describe())
        self.assertNotIn("private detail", summary)
        self.assertNotIn("2026", summary)

    def test_does_not_reuse_old_telemetry_or_memory(self):
        old = SETUP + [(1, MEM), (1, xr(1, 0, 0, 0)), (11, xr(11))]
        self.assertEqual(parse(old).rows[0][-1], ())
        self.assertFalse(parse(old + [(12, START)]).rows)
        self.assertIsNone(parse(old[1:]))

    def test_simulator_and_direct_depth(self):
        depth = VIEW.replace("fixed", "depth").replace("True VR Fixed", "Depth").replace("active 1", "active 0")
        s = parse(SETUP + [(0, "Timing Depth. Take 1, map 375."), (1, depth),
                           (1, xr(1, 0, 0, 0)), (2, scene(2)), (11, xr(11)), (12, scene(402))])
        self.assertTrue(s.simulated)
        self.assertEqual(len(s.rows), 1)
        self.assertEqual(s.rows[0][1], "depth-direct")

    def test_reset_pause_and_reentry_without_resize(self):
        for msg in (VIEW.replace("paused 0", "paused 1"), "VR capture stopped.",
                    "Starting third-person capture on map 375.", "Depth fallback.",
                    "Game phase loading, was world.", "Render state unknown",
                    "Back in the live world after 1.1 s", "Geometry acknowledged 4.",
                    "Geometry retrying empty frame 2."):
            s = parse(SETUP + [(1, scene(12)), (2, xr(2, 0, 0, 0)),
                               (4, msg), (11, scene(412)), (12, xr(12))])
            self.assertFalse(s.rows)
        resumed = SETUP + [(1, scene(12)), (2, VIEW.replace("paused 0", "paused 1")),
                           (11, VIEW), (12, scene(400)), (22, scene(850))]
        self.assertEqual(parse(resumed).rows[0][5], 45)

    def test_two_launches_and_asymmetric_eye_sizes(self):
        mixed = [(0, "Timing worker. Take 6, map 375."), (1, xr(1, 0, 0, 0)),
                 (11, xr(11, pixels=1799100000))]
        first, second = parse(SETUP + mixed + SETUP + [(1, xr(1, 0, 0, 0)), (11, xr(11))], launches)
        self.assertEqual(first.rows, [])
        self.assertTrue(first.simulated)
        self.assertIn("measured 1999000.0", "\n".join(first.describe()))
        self.assertFalse(second.simulated)
        self.assertEqual(len(second.rows), 1)
        self.assertEqual(second.size_mismatches, 0)

    def test_resize_or_changed_thread(self):
        for msg in (SIZE.replace("1000", "2000"), VIEW.replace("active 1", "active 0"),
                    "Head thread off for this VR session.", "OpenXR stereo active at unknown"):
            s = parse(SETUP + [(1, xr(1, 0, 0, 0)), (2, msg), (11, xr(11))])
            self.assertFalse(s.rows)

    def test_clock_gap_missing_memory_and_decreasing_counts(self):
        for stop in (xr(11, pixels=1), xr(11, frames=12), xr(11, submitted=0), xr(11, pixels=0),
                     xr(16), "XR totals at unknown"):
            s = parse(SETUP + [(1, xr(1, 0, 0, 0)), (11, stop)])
            self.assertFalse(s.rows)
            self.assertEqual(s.rejected, 1)
        s = parse(SETUP + [(1, xr(1)), (11, xr(11, 5, 5, 10000000))])
        self.assertFalse(s.rows)
        self.assertTrue(s.rejected)
        for second, serial in ((11, 1), (11, 100), (16, 500), (0, 225)):
            self.assertFalse(parse(SETUP + [(1, scene(100)), (second, scene(serial))]).rows)


if __name__ == "__main__":
    unittest.main()
