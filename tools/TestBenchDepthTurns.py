import json
import unittest

from BenchDepthTurns import analyze


def log(*messages):
    return ["2027-01-01 01:03:44.012 [GW2 VR] [INFO]  "+message+"\n" for message in messages]


def opening(version=41):
    return log(f"GW2VR 0.9.51.{version} starts on its own.",
               "Render state fixed, selected True Depth Fixed, paused 0. Head requested 1.")


def group(i, *, reasons=True, clock=None, binding=None, worker=1, extra=0):
    t = 10000*i
    data = log(f"World totals at {t} ms. Views {900*i+extra}, fresh {180*i}, scenes {120*i}, "
               f"age sum {300*i} ms, eased 0/0, missed 0. Worker {worker}, eye 2000x2000, "
               "period 11.11, span 30.00, cost fraction 0.500, interval 50.00, latency 15.00, warp 1.00 ms.",
               f"True Depth totals at {t} ms. Views {900*i}, both eyes supplied {890*i}, "
               f"distinct center sources {500*i}, source age sum {8900*i} ms.")
    if reasons:
        stamp = t if clock is None else clock
        end = i if binding is None else binding
        data += log(f"True Depth turns at {stamp} ms. Kept {100*i}, bounded {33*i}. "
                    f"Missing source {2*i}, seat {3*i}, placement {4*i}, binding {end}.")
    return data


class BenchDepthTurnsTests(unittest.TestCase):
    def test_counts_and_privacy(self):
        result = analyze(opening()+group(1)+log("Right-drag camera pitch 0. NeverExportText",
                                                 "Left-drag camera pitch 4")+group(2))
        self.assertEqual(result["rejected"], 0)
        self.assertNotIn("NeverExportText", json.dumps(result))
        self.assertEqual(result["windows"], [dict(mode="Fixed", worker=True, ms=10000, views=900,
                         both=890, distinct=500, misses=10, kept=100, bounded=33, noSource=2, seat=3,
                         placement=4, binding=1, leftEnded=1, rightEnded=1, suppliedSourceAgeMs=10.)])

    def test_no_join(self):
        for alt in [group(2, clock=20100), group(2, binding=10), group(2, extra=1),
                    group(2, worker=0), group(3), group(1), group(2, reasons=False)+group(3)]:
            r = analyze(opening()+group(1)+alt)
            self.assertFalse(r["windows"])
            self.assertGreater(r["rejected"], 0)
        self.assertTrue(analyze(opening()+group(1, reasons=False))["incomplete"])

    def test_scope(self):
        a = opening()+group(1)
        for transition in ["Game phase world, was loading.", "Guild Wars 2 is in the background.",
                           "OpenXR stereo active at 2000 x 2000 per eye.",
                           "Render state fixed, selected True VR Fixed, paused 0. Head requested 1."]:
            self.assertEqual(analyze(a+log(transition)+group(2))["windows"], [])
        b = a+log("Render state orbit, selected True Depth, paused 0. Head requested 1.")+group(2)+group(3)
        self.assertEqual([r["mode"] for r in analyze(b)["windows"]], ["Orbit"])
        self.assertEqual(analyze(b+opening()+group(1))["windows"], [])
        self.assertEqual(analyze(group(1)+group(2))["windows"], [])

    def test_path_identity(self):
        def path(i, g=0, t=None):
            return log(f"True Depth path at {10000*i if t is None else t} ms. "
                       f"Kept clock {i}, gap {2*i}, arm {i}. Lost geometry {g}, source {i}, "
                       f"clock {i}, gap {i}, pivot 0, arm {i}, room 0.")
        a = opening(42)+group(1)+path(1)+group(2)
        self.assertTrue(analyze(a)["incomplete"])
        self.assertFalse(analyze(a+path(2, g=1))["windows"])
        self.assertFalse(analyze(a+path(2, t=10010))["windows"])
        self.assertFalse(analyze(a+group(3)+path(3))["windows"])
        row, = analyze(a+path(2))["windows"]
        self.assertEqual([row["placement"],row["origin"],row["sweepGap"],row["room"]],[4,1,2,0])

    def test_historical(self):
        old = analyze(opening(40)+group(1, reasons=False)+group(2, reasons=False))
        self.assertFalse(old["reasons"])
        self.assertNotIn("kept", old["windows"][0])
        self.assertEqual(old["windows"][0]["misses"], 10)


if __name__ == "__main__":
    unittest.main()
