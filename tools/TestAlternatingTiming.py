import unittest
from AlternatingTiming import scores, summary, close, windows
from TestSceneTiming import sample
from TestDriverCost import fixture


def stream(cross):
    base=fixture()[1]
    handoffs=0
    rows=[]
    for i in range(9*90,26*90):
        r=sample(i)
        slot=int((r["s"]-9.75)//2)
        active=0<=slot<8 and (1,2,2,1,1,2,2,1)[slot]==cross
        handoffs+=2 if active else 34
        for k,v in base.items():
            if k not in r and k not in ("stage","sfMode"):
                r[k]=v*i
        r.update(stage=0,sfCross=cross,sfExperiment=2,sfMode=2 if active else 0,
                 tlMode=0,tlRequested=2,tlApplied=2,tlSwapWaits=0,tlSwapUs=0,
                 tlSent=i,tlIntervals=i,tlCycleUs=i*25000,tlSubmittedUs=i*3000,tlObservedUs=0,
                 tlPriorLeft=0,tlProven=0,tlOverlap=0,tlBlocked=0,tlLate=0,tlBackoff=0,
                 panShown=i*.01,panNative=i*.01,panTarget=i*.01,interior=0,
                 sfCalls=handoffs,tiles=12,failedTiles=0,recycled=3,tileBytes=1<<20)
        rows.append(r)
    return rows


class Alternating(unittest.TestCase):
    def test_balance(self):
        for cross in (1,2):
            data=stream(cross)
            key,result=scores(data)
            self.assertEqual(key,(2,cross,1821,1821,90,0))
            self.assertEqual(len(result),4)
            for a,b in result:
                self.assertFalse(a["active"])
                self.assertTrue(b["active"])
                self.assertTrue(close(a,b))
                self.assertFalse(close(a,dict(b,draws=60)))
            a,b=summary(result)
            self.assertEqual((a["handoffs"],b["handoffs"]),(34,2))
            self.assertEqual((a["stuck"],b["stuck"]),(0,0))
            self.assertAlmostEqual(a["pairs"],b["pairs"],delta=.25)

    def test_interruption(self):
        data=stream(1)
        for k,v in (("thread",0),("failed",1),("sfMode",0),("sfCross",2),("w",10),("tlMode",1)):
            rows=list(data)
            rows[110]=dict(rows[110],**{k:v})
            with self.assertRaises(ValueError,msg=k):
                scores(rows)
        with self.assertRaises(ValueError):
            windows(data[:-80])

    def test_omit_transitions(self):
        data=stream(2)
        for row in data:
            if (row["s"]-9.75)%2<.249:
                row["failed"]=1
        scores(data)
