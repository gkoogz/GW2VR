"""No game or GPU. Check that display, pair and scene clocks stay distinct."""
from copy import deepcopy
import unittest
from BenchPlan import design
from BenchPlayerScore import measure
from BenchPlayer import once


class PlayerEvidence(unittest.TestCase):
    def setUp(self):
        self.plan=design(1,views=["frame:90:100"],player=True)
        self.take=self.plan["takes"][0]
        # 90 Hz display, 45 stereo pairs/sec and 15 new worlds/sec.
        self.rows=[dict(s=i/90,submit=700+i*1000/90,predict=710+i*1000/90+(.12 if i%2 else 0),
                        pair=1+i//2,fresh=int(i%2==0),scene=1+i//6,projected=1,stage=0,
                        geometry=1,thread=1,failed=0,hz=90,w=3036,h=3036,profile=0,glance=0,
                        sceneAge=103,focused=1,ease=0,turnDeg=1.,deferred=0) for i in range(2700)]
    def score(self):
        return measure(self.rows,self.take,self.plan)

    def test_distinct_clocks(self):
        m=self.score()
        self.assertAlmostEqual(m["displayHz"],90)
        self.assertAlmostEqual(m["scenesHz"],15,delta=.05)
        self.assertAlmostEqual(m["pairsHz"],45,delta=.05)
        self.assertEqual(m["missing"],0)
        self.assertAlmostEqual(m["gap95"],1000/15)
        self.assertEqual(m["hold100"],0)
        self.assertEqual(m["maxPressurePct"],0)
        self.rows[801]["focused"]=0
        self.assertEqual(self.score()["focusLoss"],1)

    def test_changed_conditions_or_order(self):
        for update in [dict(w=1821),dict(profile=1),dict(hz=80),dict(fresh=0),dict(pair=1),
                       dict(projected=0),dict(stage=1),dict(geometry=0),dict(failed=1),dict(glance=1),
                       dict(ease=3),dict(deferred=1),dict(deferred=-1)]:
            old=deepcopy(self.rows[900])
            self.rows[900].update(update)
            with self.assertRaises(ValueError):
                self.score()
            self.rows[900]=old
        del self.rows[900:918]
        m=self.score()
        self.assertEqual(m["missing"],18)
        self.assertEqual(m["hold100"],1)

    def test_instrumentation_fails_closed(self):
        self.assertEqual(once("abc","b","d"),"adc")
        for src in ("ac","abbc"):
            with self.assertRaises(ValueError):
                once(src,"b","d")


if __name__=="__main__":
    unittest.main()
