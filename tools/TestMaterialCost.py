from unittest import main, TestCase
from MaterialCost import analyze, KINDS, FRESH, PUBLISH


def fixture():
    result = []
    for i in range(81):
        r = dict(s=i/80, stage=0, projected=1, geometry=1, failed=0,
                 pcPosts=i, pcDropped=0, mtOffered=128*i, mtSkipped=0,
                 mtBareGood=4*i, mtFullGood=4*i)
        for k in KINDS:
            r["mt"+k+"N"] = (16 if k == "Empty" else 4)*i
            scale = {"Bare": 410, "Full": 620, "Stage": 110, "Empty": 10}.get(k, 40)
            r["mt"+k+"Ns"] = r["mt"+k+"N"]*scale
        result.append(r)
    return result


class TestMaterial(TestCase):
    def test_rates(self):
        row = analyze(fixture(), 0, 1)
        self.assertEqual(row["draws"], 128)
        self.assertEqual(row["meanNs"], 400)
        self.assertAlmostEqual(row["LookupMs"], 70*128/1e6)
        self.assertAlmostEqual(row["UnattributedMs"], 90*128/1e6)

    def test_reject(self):
        for change in ("mtFreshNs", "mtFullN", "mtViewN", "mtEmptyN", "mtDescN", "pcDropped"):
            rows = fixture()
            rows[79][change] += 100000
            with self.assertRaises(ValueError, msg=change):
                analyze(rows, 0, 1)

    def test_slow_tail(self):
        rows=fixture()
        for i, r in enumerate(rows):
            for k in ["Fresh", *FRESH, *PUBLISH]:
                r["mt"+k+"SlowN"] = r["mt"+k+"SlowNs"] = 0
                if k != "Fresh":
                    r["mt"+k+"N"] = r["mt"+k+"Ns"] = 0
            for k in ("Full", "Stage", "Fresh"):
                r["mt"+k+"Ns"] += i*220000
            for k in ("Fresh", "Light", "Release"):
                r["mt"+k+"SlowN"] = i
                r["mt"+k+"SlowNs"] = i*210000
                if k != "Fresh":
                    r["mt"+k+"N"] = i
                    r["mt"+k+"Ns"] = i*210000
        self.assertEqual(analyze(rows,0,1)["ReleaseSlow"], 79)
        rows[79]["mtReleaseNs"] += 1
        with self.assertRaises(ValueError):
            analyze(rows,0,1)


if __name__ == "__main__":
    main()
