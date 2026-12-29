import unittest

from PageTiming import analyze, COLUMNS


def frame(second, n=1, **overrides):
    d = dict(Pages=2, Equal=1, Bytes=2048, Dirty=256, Spans=3, Unchanged=2, Ten=1,
             Quarter=2, Packet=272, Us=14, Skipped=0)
    return {"s": second, "projected": 1, **{"cb" + k: n*d[k] for k in COLUMNS}, **overrides}


class PackedRows(unittest.TestCase):
    def test_bracket(self):
        result = analyze([frame(9), frame(10), frame(11), frame(12, cbPages=4),
                          frame(13, 2), frame(14, 2), frame(15, 2, cbPages=5)], "cb")
        self.assertEqual((result["pages"], result["equal"], result["meanKiB"]), (2, 1, 1))
        self.assertEqual(result["dirtyPct"], 12.5)
        self.assertEqual(result["packetSavingPct"], 100*(1-272/2048))
        self.assertEqual(result["atMost10Pct"], 50)
        self.assertEqual(result["atMost25Pct"], 100)
        self.assertEqual(result["runsPerPage"], 1.5)
        self.assertEqual(result["probeUs"], 7)

    def test_inconsistent(self):
        for extra in (dict(cbSpans=500), dict(cbDirty=511), dict(cbQuarter=10),
                      dict(cbPages=1), dict(cbPacket=4096)):
            with self.assertRaises(ValueError):
                analyze([frame(10), frame(11), frame(12, 2, **extra), frame(13, 2, **extra)], "cb")
        with self.assertRaises(ValueError):
            analyze([frame(12), frame(14, 2)], "cb")
        with self.assertRaises(ValueError):
            analyze([frame(12), frame(13), frame(14), frame(15, 2, projected=0)], "cb")


if __name__ == "__main__":
    unittest.main()
