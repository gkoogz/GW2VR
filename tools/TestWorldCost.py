from unittest import TestCase, main
from WorldCost import summarize


def run(half=False, cleared=False):
    return [dict(s=i/80, submit=12.5*i, projected=1, geometry=1, thread=1, stage=0, failed=0,
                 w=1821, h=1821, requestedHz=80, pair=i//2, scene=i//3, source=i//2,
                 workerWidth=1288 if half else 1821, fixedPixels=1, halfPixels=half, sameView=0,
                 captureOnly=cleared, newOnly=0, heldStarts=0, redraws=0, emptyEyes=2*(i//2) if cleared else 0,
                 gpu=16 if not i%8 else 0, calls=800, adjacent=1, pairAge=44, sceneAge=100,
                 turnDeg=2, moveMM=300, outside=int(i==2), interior=0) for i in range(81)]


class TestSweep(TestCase):
    def test_independent_rates(self):
        x=run(True)
        for r in x[21:]:
            r["scene"]+=1
        result=summarize(x, 0, 1)
        self.assertEqual([result[k] for k in ("width","edge","core","gpuSpan","missedScenes")],
                         [1288,1,0,16,1])
        self.assertEqual(result["shown"], 80)
        self.assertLess(result["scenes"], result["pairs"])
        self.assertGreater(summarize(run(cleared=True), 0, 1)["emptyEyes"], 0)

    def test_mixed(self):
        for change in ({"stage":1},{"failed":1},{"s":.1},{"submit":10},{"scene":3},
                       {"newOnly":1},{"w":1288},{"workerWidth":1288},{"emptyEyes":1}):
            x=run()
            x[49].update(change)
            with self.assertRaises(ValueError, msg=str(change)):
                summarize(x,0,1)

    def test_quiet(self):
        rows=run()
        for i,r in enumerate(rows):
            r.update(quietWait=1,heldStarts=int(i>50))
        self.assertEqual(summarize(rows,0,1)["held"],1)
        rows[9]["quietWait"]=0
        with self.assertRaises(ValueError):
            summarize(rows,0,1)

    def test_unsupported(self):
        for change in ({"sameView":1},{"fixedPixels":0},{"captureOnly":1},{"workerWidth":1821}):
            x=run(True)
            for r in x:
                r.update(change)
            with self.assertRaises(ValueError):
                summarize(x,0,1)


if __name__=="__main__":
    main()
