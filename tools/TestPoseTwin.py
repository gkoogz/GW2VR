import unittest

from PoseTwin import analyze


def entries(mode=1):
    r = dict(projected=1, failed=0, geometry=1, adTwinMode=mode, adTwinValid=1,
             adTime=100, adMembers=5, adRendered=4, adJoined=4, adSliding=1, adStopped=0,
             adHalt=0, adClothMixed=0, adPlayerSplit=0, adJointTested=0, adJointAccepted=0,
             adTwinMembers=5, adTwinRendered=4, adTwinJoined=4, adTwinSliding=1, adTwinStopped=0,
             adTwinHalt=0, adTwinMixed=0, adTwinSplit=0, adTwinTested=0, adTwinAccepted=0)
    return [dict(r, adTick=i+1, s=10+i*.025, predict=200+25*i,
                 adPose=100+25*i, adTwinPose=100+25*i, adSample=135+25*i, adTwinSample=135+25*i)
            for i in range(3)]


class PoseTwinTests(unittest.TestCase):
    def test_kept_indices_and_source_lag(self):
        rows = entries(3)
        for i, r in enumerate(rows):
            r["adJointRestored"] = 10+i*3
        rows[1].update(adSliding=0, adJoined=0, adMembers=6, adTwinMembers=6)
        rows[1]["adPose"] = rows[0]["adPose"]
        _, c = analyze(rows)
        self.assertEqual(c["restored"], 3*(len(rows)-1))
        self.assertEqual((c["proofStill"], c["lost"], c["lostOnChange"]), (1,1,1))
        self.assertEqual(c["proofDelayUs"]-c["standardDelayUs"], 25000)
        rows[-1]["adJointRestored"] = 0
        with self.assertRaisesRegex(ValueError, "resident joint"):
            analyze(rows)

    def test_reject_future_pose(self):
        rows = entries(2)
        rows[-1]["adTwinPose"] = rows[-1]["adSample"]+.1
        with self.assertRaisesRegex(ValueError, "beyond its source"):
            analyze(rows)

    def test_identical_and_repeated(self):
        rows = entries()
        rows.insert(1, dict(rows[0], s=10.0125, predict=212.5))
        policy, counts = analyze(rows)
        self.assertEqual((policy, counts["pairs"], counts["steps"]), (1, 3, 2))
        self.assertEqual(counts["proofStepUs"], 0)
        rows[-1]["adTwinPose"] -= .1
        with self.assertRaisesRegex(ValueError, "Identical"):
            analyze(rows)

    def test_both_orders(self):
        for mode in (2, 3):
            rows = entries(mode)
            if mode == 2:
                rows[1].update(adPose=157, adJoined=0, adSliding=0, adTwinTested=2, adTwinAccepted=1)
            else:
                rows[1].update(adTwinPose=157, adTwinJoined=0, adTwinSliding=0, adJointTested=2, adJointAccepted=1)
            _, c = analyze(rows)
            self.assertEqual((c["rescued"], c["lost"], c["accepted"], c["tested"]), (1, 0, 1, 2))
            self.assertEqual((c["standardJump"], c["standardBack"], c["proofJump"]), (2, 1, 0))

    def test_no_cherry_picking(self):
        for changes in (dict(adTwinMode=2), dict(adTwinValid=0), dict(adTwinRendered=3),
                        dict(adTwinSample=1), dict(adTwinAccepted=1), dict(adTick=0),
                        dict(adTwinTested=1), dict(adTwinJoined=5), dict(failed=1)):
            rows = entries(3)
            rows[-1].update(changes)
            with self.assertRaises(ValueError):
                analyze(rows)

    def test_missing_samples_break_adjacency(self):
        rows = entries()
        rows[1]["adTime"] = 0
        with self.assertRaisesRegex(ValueError, "consecutive"):
            analyze(rows)

    def test_affine_checks_follow_order(self):
        for mode in (2, 3):
            rows = entries(mode)
            if mode == 2:
                rows[1].update(adTwinTested=2, adTwinAccepted=1, adTwinAffine=1, adTwinFailure=32+64+256)
            else:
                rows[1].update(adJointTested=2, adJointAccepted=1, adAffine=1, adFailure=32+64+256)
            _, c = analyze(rows)
            self.assertEqual([c[k] for k in "affine failures basis travel prior display".split()],
                             [1, 1, 1, 1, 0, 1])
            rows[0]["adTwinFailure"] = 512
            with self.assertRaises(ValueError):
                analyze(rows)


if __name__ == "__main__":
    unittest.main()
