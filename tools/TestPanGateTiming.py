import math
import unittest
from PanGateTiming import counts, flags


def frame(t, angle, shown=0., mask=16, seq=1):
    return dict(s=t, panTarget=math.radians(angle), panShown=math.radians(shown),
                panGate=mask, projected=1, source=seq, failed=0)


class GateTiming(unittest.TestCase):
    def test_visible_steps(self):
        rows = [frame(10, 0), frame(10.01, .25), frame(10.02, .75, seq=2),
                frame(10.03, 1.5, .2), frame(10.04, 2, .2, 16 + 512)]
        total, held, causes, periods = counts(rows)
        self.assertEqual((total, held), (4, 3))
        self.assertEqual(causes, {"obstacle": 3, "clock": 1})
        self.assertEqual((len(periods), periods[0]["sources"]), (2, 1))

    def test_wrap_and_legacy(self):
        rows = [frame(11, 179.98, 179.999), frame(12, -179.98, -179.999), frame(13, -179., -179.999)]
        for r in rows:
            r.pop("panGate")
        self.assertEqual(counts(rows)[:3], (1, 1, {"unmeasured": 1}))

    def test_invalid(self):
        for v in [-1, 32768, 1.5]:
            with self.assertRaises(ValueError):
                flags(v)
        rows = [frame(10, 0), frame(11, 1)]
        rows[1]["projected"] = 0
        with self.assertRaises(ValueError):
            counts(rows)


if __name__ == "__main__":
    unittest.main()
