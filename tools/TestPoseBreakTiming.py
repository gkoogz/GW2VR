import unittest
from PoseBreakTiming import summarize


def record(step, smooth):
    return dict(s=11+step*.02, adTick=step+1, projected=1, failed=0, adTime=120+step*22,
                adPose=100+22*step-37*smooth, predict=160+step*25, adSliding=smooth,
                adGlides=smooth*3, adMembers=4, adRendered=3, adJoined=smooth*3, adBound=5,
                adBlocker=1-smooth, adPresent=0, adInterrupted=3, adHalt=0, adReason=6,
                adAction=1, adCapture=2, adCohort=0, adBytes=1800, adHasLink=0, adStopped=0)


class PoseBreak(unittest.TestCase):
    def test_repeats_and_reversal(self):
        a, b, c = record(0, 1), record(1, 0), record(2, 1)
        stats, cases, timing = summarize([a, dict(a, predict=172), b, b, c])
        self.assertEqual((stats["pairs"], stats["body"], stats["moving"]), (3, 3, 2))
        self.assertEqual((stats["stops"], stats["backwards"], stats["visibleCandidate"]), (1, 1, 0))
        self.assertEqual(timing, dict(stop=[34], start=[-40]))
        self.assertEqual(cases[("adopt", "boundary", "part", "joints", 1800, 0, 0, 0)], 1)

    def test_unavailable_breaks_interval(self):
        stats, _, _ = summarize([record(0, 1), dict(record(1, 0), adTime=0), record(2, 1)])
        self.assertEqual((stats["unavailable"], stats["backwards"], stats["stops"]), (1, 0, 0))

    def test_stream_camera(self):
        ok = dict(record(1, 1), adViewTrials=8, adViewProof=5, adViewSaved=3, adViewLost=0,
                  adViewAccepted=2, adOldView=0, adJSlot=0)
        legacy = dict(record(0, 0), adViewTrials=4, adViewProof=0, adViewSaved=0, adViewLost=0,
                      adViewAccepted=0, adOldView=1, adJSlot=1, adStreamed=1, adJN=3, adJTouch=1,
                      adJProjection=1, adJView=4, adJShown=4)
        stats, _, _ = summarize([legacy, ok, ok])
        self.assertEqual((stats["streamsCompared"], stats["passedVertices"], stats["affectedPairs"],
                          stats["affectedWithPlayerBlend"], stats["streamViewBlocker"]), (12, 2, 1, 1, 1))
        for key, value in (("adViewProof", 2), ("adViewAccepted", 4), ("adViewLost", 3), ("adOldView", 1)):
            with self.assertRaises(ValueError):
                summarize([legacy, dict(ok, **{key:value})])
        with self.assertRaises(ValueError):
            summarize([dict(legacy, adJSlot=2), ok])

    def test_bad_data(self):
        for key, value in (("adJoined", 7), ("adTick", 0), ("projected", 0), ("failed", 1)):
            with self.assertRaises(ValueError):
                summarize([record(0, 1), dict(record(1, 0), **{key: value})])

    def test_group_scope(self):
        saved = dict(record(1, 1), adGroupOther=1, adGroupSaved=1, adOtherSeen=1,
                     adJointShape=0, adJointFar=0)
        stats, _, _ = summarize([record(0, 1), saved, saved])
        self.assertEqual((stats["otherGroup"], stats["otherSubmitted"], stats["playerContinued"]), (1, 1, 1))
        with self.assertRaises(ValueError):
            summarize([record(0, 1), dict(saved, adJoined=0)])


if __name__ == "__main__":
    unittest.main()
