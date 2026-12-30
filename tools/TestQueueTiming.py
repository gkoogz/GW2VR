import unittest
from TestCopyTiming import rows
from QueueTiming import describe, metrics


def sample():
    for row in rows():
        yield dict(row,finished=row["issued"]+1.,handed=row["issued"]+.5,shift=99.,
                   limit=53,kind=2 if row["eye"]==2 else 0)


class QueueTime(unittest.TestCase):
    def test_classification(self):
        limit,rate,groups = describe(list(sample()),20,60)
        self.assertEqual(limit,53)
        self.assertEqual(rate,[100,100,100])
        self.assertEqual(len(groups["fresh busy"]),4)
        self.assertEqual(groups["fresh"][0],
                         dict(ms=5,issue=1,wait=1,lag=5,game=5,display=1))
        self.assertEqual(len(groups["full game"]),2)
        self.assertEqual(len(groups["display"]),4)

    def test_no_crossing(self):
        data = list(sample())
        for row in data:
            if row["eye"] == 0:
                row["end"] = row["start"]+3
            elif row["eye"] == 2:
                row["kind"] = 1
        _,_,groups = describe(data,20,60)
        self.assertEqual(len(groups["repeat alone"]),4)
        self.assertNotIn("fresh",groups)
        self.assertNotIn("repeat busy",groups)

    def test_reject(self):
        data = list(sample())
        for shift in (0,200,50):
            with self.assertRaises(ValueError):
                metrics(dict(data[7],shift=shift))
        data[7]["limit"]=0
        with self.assertRaises(ValueError):
            describe(data,20,60)
