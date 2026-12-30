import unittest
from TestQueueTiming import sample
from DisplayReleaseTiming import examine


class DisplayReleaseTests(unittest.TestCase):
    @staticmethod
    def samples():
        return [dict(r, limit=0) for r in sample()]

    def test_wait(self):
        rows = self.samples()
        rows[6].update(offers=3, released=2, lateUs=523, flushUs=74)
        stats = examine(rows, 20, 60)
        self.assertEqual((stats["total"],stats["idle"],stats["idle90"]),(4,4,1))
        self.assertEqual((stats["sends"],stats["offers"],stats["delayUs"],stats["cpuUs"]),(2,3,261.5,37))

    def test_pending(self):
        rows = self.samples()
        rows[8]["issued"]-=1.5
        self.assertEqual(examine(rows, 20, 60)["idle"],3)

    def test_refuse(self):
        for update in (dict(limit=30),dict(released=1),dict(flushUs=100),
                       dict(offers=1,released=1,lateUs=1501)):
            rows = self.samples()
            rows[6].update(**update)
            with self.assertRaises(ValueError):
                examine(rows, 20, 60)
        rows = self.samples()
        rows[8]["shift"]=0
        with self.assertRaises(ValueError):
            examine(rows, 20, 60)
