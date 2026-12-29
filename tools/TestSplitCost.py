from unittest import TestCase, main
from SplitCost import summarize


def data():
    return [dict(s=i/80, failed=0, geometry=1, projected=1, stage=0, pcPosts=i, pcDropped=0,
                 hsChecked=1, hsWrong=0, hsControlN=4*i, hsControlNs=i*1200000,
                 hsPilotN=5*i, hsPilotNs=i*1000000) for i in range(81)]


class SplitCostTest(TestCase):
    def test_cost(self):
        r, = summarize(data(), 0, 1)
        self.assertEqual(r["potentialMs"], .9)
        self.assertEqual(r["checked"], 0)

    def test_fail_closed(self):
        for patch in (dict(hsWrong=1), dict(hsChecked=2), dict(pcDropped=1),
                      dict(geometry=0), dict(hsControlN=0), dict(hsPilotNs=0)):
            take = data()
            take[39].update(patch)
            with self.assertRaises(ValueError):
                list(summarize(take, 0, 1))


if __name__ == "__main__":
    main()
