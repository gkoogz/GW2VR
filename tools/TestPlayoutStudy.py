import math
import unittest

from PlayoutStudy import Bracket, Clock, distinct, replay, summarize


def row(i):
    sample = 920 + i*40
    return dict(s=11+i*.025, failed=0, projected=1, geometry=1, thread=1, scene=3,
                adTick=13+2*i, predict=1050+25*i, adTime=1000+25*i, adSample=sample,
                adPublication=sample+5, adPose=sample-20, adShadow=sample-10,
                adAction=1, adSliding=1, adMembers=3, adGlides=3, adJoined=3,
                adRendered=3, adBound=4, adStopped=0, adPlayerSplit=0)


class Playout(unittest.TestCase):
    def test_only_actual_endpoints(self):
        c = Clock()
        self.assertEqual(c.step(1000, 900, 1, True, True), Bracket(900, 900, 900))
        # The old body can travel at least half way across a large new gap.
        self.assertEqual(c.step(1020, 980, 1, True, True), Bracket(900, 980, 940))
        p = c.step(1045, 1010, 2, True, True)
        self.assertEqual(p, Bracket(980, 1010, 980))
        self.assertEqual(p.weight, 0)
        p = c.step(1065, 1010, 2, False, True)
        self.assertEqual(p, Bracket(980, 1010, 1000))
        self.assertAlmostEqual(p.weight, 2/3)
        self.assertEqual(c.step(1085, 1010, 2, False, True).time, 1010)

    def test_stop_discards_the_old_interval(self):
        c = Clock()
        c.step(1000, 900, 1, True, True)
        c.step(1025, 960, 1, True, True)
        self.assertEqual(c.step(1050, 960, 1, False, False), Bracket(960, 960, 960))
        self.assertEqual(c.step(1065, 960, 1, False, True).weight, 1)
        self.assertEqual(c.step(1090, 1040, 1, True, True), Bracket(960, 1040, 1000))

    def test_rebase_cannot_transfer_a_second_time(self):
        c = Clock()
        c.step(1000, 890, 2, True, True)
        c.step(1020, 1000, 3, True, True)
        self.assertEqual(c.step(1040, 1000, 4, False, True), Bracket(1000, 1000, 1000))

    def test_age_continuity_and_epoch_guards(self):
        for now, sample, scene, adopt in ((1025, 880, 2, True), (1025, 960, 4, True),
                                          (1080, 1010, 2, True), (1025, 960, 2, False),
                                          (1025, 860, 2, True), (1025, 960, 1, True)):
            c = Clock()
            c.step(1000, 860, 2, True, True)
            self.assertEqual(c.step(now, sample, scene, adopt, True).weight, 1)
        c = Clock()
        c.step(1000, 740, 1, False, False)
        self.assertEqual(c.step(1020, 1000, 1, True, True).weight, 1)
        for now, sample in ((1019, 1001), (1025, 999), (1025, 1026), (math.inf, 1001)):
            with self.assertRaises(ValueError):
                c.step(now, sample, 1, True, True)

    def test_body_vote_is_atomic(self):
        for changes in (dict(adJoined=2), dict(adStopped=1), dict(adPlayerSplit=1),
                        dict(adJoined=0, adRendered=0), dict(adJoined=0, adSliding=0)):
            for mode in ("members", "submitted"):
                sample = dict(row(1), **changes)
                p = list(replay([row(0), sample], mode))[-1]
                self.assertEqual(p, Bracket(960, 960, 960))
        hidden = dict(row(1), adMembers=4)
        self.assertEqual(list(replay([row(0), hidden], "members"))[-1].weight, 1)
        self.assertLess(list(replay([row(0), hidden], "submitted"))[-1].weight, 1)

    def test_no_lookahead_or_repeated_credit(self):
        rows = [row(0), dict(row(0), predict=1062.5), row(1), row(2)]
        pairs = distinct(rows)
        self.assertEqual(len(pairs), 3)
        changes = [dict(r, predict=r["predict"]+3*i, adPose=r["adSample"]) for i, r in enumerate(pairs)]
        mode = "submitted"
        self.assertEqual(list(replay(pairs, mode))[:2], list(replay(changes[:2], mode)))

    def test_pooling_counts_every_transition_once(self):
        t1, t2 = [row(0), row(1)], [row(0), row(1), row(2)]
        t2[-1].update(adJoined=1, predict=1125)
        t2[-2].update(adJoined=2)
        stats = {s["clock"]: s for s in summarize([t1, t2])}
        a = stats["submitted"]
        self.assertEqual((a["transitions"], a["observedPartial"], a["reversed"]), (3, 2, 0))
        self.assertEqual(a["fixedSteps"], 2)
        self.assertAlmostEqual(a["floorMs"], math.sqrt((15**2+10**2)/3), places=3)
        self.assertAlmostEqual(stats["recorded"]["rmsMs"], math.sqrt((2*15**2+10**2)/3), places=3)

    def test_reject_bad_recordings(self):
        for changes in (dict(failed=1), dict(adJoined=4), dict(adTick=1), dict(adPublication=1100),
                        dict(adTime=math.nan), dict(adSample=900), dict(adPose=987),
                        dict(adTime=1100), dict(adRendered=5), dict(adShadow=970)):
            with self.assertRaises(ValueError):
                distinct([row(0), dict(row(1), **changes)])
        with self.assertRaises(ValueError):
            distinct([row(0), dict(row(0), adPose=905), row(1)])


if __name__ == "__main__":
    unittest.main()
