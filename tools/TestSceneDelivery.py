import unittest

from SceneDelivery import explain, summarize
from TestStereoCycle import inputs


def delivery():
    rows, stamps = inputs()
    for i, row in enumerate(rows):
        start = row["adBegan"]
        t = 1000 + 40 * (i // 2)
        row.update(sdScene=row["scene"], sdBegan=t-50, sdSealed=t-45, sdRead=t-36,
                   sdPublished=t-33, sdPicked=t-10, sdUploaded=t-8,
                   sdBuilt=t-1, sdJoined=t+.04, sdRequest=start-3, sdFirst=start-1.5,
                   sdDue=start if i == 1 else start+3, sdShort=int(i == 2))
    return rows, stamps


class TestSceneDelivery(unittest.TestCase):
    def test_source_is_not_recharged_on_redraw(self):
        rows, stamps = delivery()
        rows.insert(1, dict(rows[0], s=10.012, submit=1031.5))
        data, missing = explain(rows, stamps)
        self.assertEqual((len(data), missing), (2, 0))
        self.assertNotIn("build", data[0])
        self.assertEqual([d["pending"] for d in data], [1.5, .5])
        full = summarize(data)
        self.assertEqual((full["fresh"], full["shorter"], full["build"]), (1, 1, 7))
        for item in data:
            self.assertEqual(item["idle"], sum(item[k] for k in ("floor", "pending", "remainder")))

    def test_completed_work_waiting_at_gate(self):
        rows, stamps = delivery()
        rows[-1].update(sdFirst=1039.5, sdDue=1039.5)
        result = explain(rows, stamps)[0]
        self.assertNotIn("gated", result[0])
        self.assertEqual(result[1]["floor"], 1.5)
        self.assertEqual(result[1]["gated"], .5)
        self.assertEqual(summarize(result)["ordinary"], 1)
        self.assertEqual(summarize(result)["gated"], .5)
        for request, expected in ((1039.25, .25), (1040., 0)):
            rows[-1]["sdRequest"] = request
            self.assertEqual(explain(rows, stamps)[0][-1]["gated"], expected)

    def test_held_or_reused_scene_cannot_change_receipt(self):
        rows, stamps = delivery()
        with self.assertRaisesRegex(ValueError, "Held"):
            explain([rows[0], dict(rows[0], sdRequest=996)]+rows[1:], stamps)
        with self.assertRaisesRegex(ValueError, "Redrawn"):
            explain([rows[0], dict(rows[1], sdSealed=956), rows[2]], stamps)

    def test_wrong_clock_and_generation(self):
        rows, stamps = delivery()
        for change in (dict(sdScene=2), dict(sdBuilt=1041), dict(sdPublished=0),
                       dict(sdJoined=1039.5, sdBuilt=1039), dict(sdFirst=1040.3),
                       dict(sdFirst=1012), dict(sdRequest=1041), dict(sdShort=2)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                explain(rows[:2]+[dict(rows[2], **change)], stamps)

    def test_skip_is_not_adjacent(self):
        rows, stamps = delivery()
        stamps[-1]["id"] += 1
        data, missing = explain(rows, stamps)
        self.assertEqual((len(data), missing, data[0]["fresh"]), (1, 1, False))

    def test_tardy_builder_cannot_block_past_due(self):
        rows, stamps = delivery()
        rows[-1].update(sdDue=1039, sdBuilt=1039.9)
        value = explain(rows, stamps)[0][-1]
        self.assertEqual((value["floor"], value["pending"], value["remainder"]), (.5, .5, 1))


if __name__ == "__main__":
    unittest.main()
