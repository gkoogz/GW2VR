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


def parse(events, read=latest):
    lines = [f"2026-11-09 14:03:{t:02}.000  [GW2 VR] [INFO]   {body}\n" for t, body in events]
    return read(lines)


class PlaytestTimingTest(unittest.TestCase):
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
