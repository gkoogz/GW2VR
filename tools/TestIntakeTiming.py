from unittest import TestCase, main
from IntakeTiming import intake, keys


def series():
    out = []
    for i in range(81):
        r = {k: 0 for k in keys}
        s = i / 80
        r.update(s=s, failed=0, stage=0, projected=1, geometry=1, thread=1,
                 scene=i // 4, source=i // 3, pair=i // 2, adjacent=int(i > 15),
                 sceneAge=70 + (i % 4) * 12.5, build=4, upload=3, queue=1, adopt=8,
                 inPosts=i // 3, inDue=i // 3, inPrimary=i // 6,
                 inBusy=(i // 3 + 1) // 2, prepCompleted=i // 4,
                 prepStarted=i // 4, prepUs=i // 4 * 450, prepHiddenUs=i // 4 * 410)
        out.append(r)
    return out


class TestIntake(TestCase):
    def test_costs(self):
        r = intake(series(), 0, 1)
        self.assertEqual((r["inBusy"],r["prepUs"],r["prepHiddenUs"]), (13,450,410))
        self.assertEqual(r["age95"], 70)
        self.assertAlmostEqual(r["scenesHz"], 19.24, places=2)

    def test_invalid(self):
        jumped = series()
        for row in jumped[32:]:
            row["scene"] += 2
        with self.assertRaisesRegex(ValueError, "Skipped scene ID"):
            intake(jumped, 0, 1)
        for change in [{"failed":1}, {"inPosts":999}, {"source":5}, {"inExtra":18}]:
            data = series()
            data[32].update(change)
            with self.assertRaises(ValueError):
                intake(data, 0, 1)
        with self.assertRaises(ValueError):
            intake(series()[:60], 0, 1)


if __name__ == "__main__":
    main()
