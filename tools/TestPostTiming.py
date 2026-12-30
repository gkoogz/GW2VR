import unittest

from PostTiming import PARTS, DETAILS, analyze


def observations():
    rows = []
    for i in range(17):
        n = i // 8
        row = dict(s=i*.03, submit=30*i, pcPosts=i, pcSpanUs=30000*i, pcSampled=n,
                   pcCommandUs=6000*n, pcNestedUs=2000*n, pcSampleSpanUs=31000*n,
                   pcSampleChargedUs=5000*n, pcDropped=0, coOverflow=0,
                   scanCount=i, piNewN=i//2)
        for part in PARTS:
            row["pc" + part + "Us"] = row["pc" + part + "N"] = 0
        row.update(pcHudUs=1000*i, pcHudLabelsUs=2000*i, pcHudLabelsN=i,
                   pcMapInputsUs=1000*i, pcMapInputsN=i)
        rows.append(row)
    return rows


class PostTest(unittest.TestCase):
    def test_preparation_and_key_release_belong_to_one_parent_each(self):
        rows = observations()
        for i, row in enumerate(rows):
            for names in DETAILS.values():
                for part in names.split():
                    row["pc" + part + "Us"] = row["pc" + part + "N"] = 0
            row.update(pcAnimateUs=100*i, pcPosePackUs=200*i, pcPosePackN=i, pcSealUs=100*i,
                       pcSealKeyUs=300*i, pcSealKeyN=i, psPackets=i, psRequests=i, psHits=i//2,
                       psData=i*150000, psVb=i*1000)
        value = analyze(rows, 0, 1, details=True)
        self.assertEqual((value["PosePackMs"], value["SealKeyMs"], value["SealKeyN"]), (.2, .3, 16))
        self.assertAlmostEqual(value["AnimateMs"], .3)
        self.assertAlmostEqual(value["SealMs"], .4)
        self.assertAlmostEqual(value["scopedMs"], 4.7)
        self.assertEqual(value["psReusePct"], 50)
        self.assertEqual(value["outsideMs"], analyze(rows, 0, 1)["outsideMs"])
        rows[-1]["psHits"] = 30
        with self.assertRaisesRegex(ValueError, "pool counts"):
            analyze(rows, 0, 1)
        with self.assertRaisesRegex(ValueError, "Missing producer counter"):
            analyze([dict(row, pcSealKeyUs=1) for row in observations()], 0, 1)

    def test_nested_command_time_already_charged(self):
        value = analyze(observations(), 0, 1, details=True)
        self.assertEqual((value["frameMs"], value["hudTotalMs"], value["HudMs"],
                          value["pickupTotalMs"], value["outsideMs"]), (30, 3, 1, 1, 26))
        self.assertEqual((value["sampleMs"], value["sampleScopedMs"], value["sampleCommandMs"],
                          value["sampleNestedMs"], value["sampleOtherMs"]), (31, 5, 6, 2, 20))
        self.assertEqual(value["HudLabelsN"], 16)
        self.assertAlmostEqual(value["newIssuedHz"], 8/.48)
        self.assertEqual(len(value), len({key.lower() for key in value}))

    def test_control_flush_and_delay_are_subdivisions_of_game_post(self):
        rows = observations()
        for i, row in enumerate(rows):
            row.update(pcPostFlushUs=50*i, pcPostFlushN=i, pcPostYieldUs=1000*i,
                       pcPostYieldN=i//2, vsRequests=80*i, vsHits=60*i,
                       vsFrames=i, vsBytes=16688*80*i)
        sample = analyze(rows, 0, 1, True)
        self.assertEqual((sample["PostMs"], sample["PostYieldN"], sample["vsReusePct"]),
                         (1.05, 8, 75))
        self.assertAlmostEqual(sample["scopedMs"], 5.05)
        rows[-1]["vsHits"] += 500
        with self.assertRaisesRegex(ValueError, "pool counts"):
            analyze(rows, 0, 1)

    def test_no_sample_is_not_zero_cost(self):
        self.assertNotIn("sampleCommandMs", analyze(observations()[:6], 0, 1))

    def test_pending_pickup_scopes_sum_once(self):
        rows = observations()
        for i, row in enumerate(rows):
            row.update(pcPostFlushUs=50*i, pcPostFlushN=i, pcPostYieldUs=100*i, pcPostYieldN=i,
                       pcPostServiceUs=800*i, pcPostServiceN=i, pcPostPickupUs=100*i, pcPostPickupN=i//4)
        sample = analyze(rows, 0, 1, True)
        self.assertEqual((sample["PostServiceN"], sample["PostPickupN"]), (16, 4))
        self.assertAlmostEqual(sample["PostMs"], 1.05)
        self.assertAlmostEqual(analyze(rows, 0, 1)["scopedMs"], 5.05)
        del rows[0]["pcPostServiceUs"]
        with self.assertRaisesRegex(ValueError, "Missing producer counter"):
            analyze(rows, 0, 1)

    def test_prepared_layout_is_not_another_charge(self):
        rows = observations()
        for i, r in enumerate(rows):
            r.update(haTried=i, haQueued=i, haBusy=0, haNoView=0, haUsed=i-i//4,
                     haLate=i//4, haMiss=0, haChecked=0, haWrong=0, haSubmitNs=i*40000,
                     haCpuNs=i*500000, haLeadNs=(i-i//4)*3000000)
        v = analyze(rows, 0, 1)
        self.assertEqual((v["haReadyPct"], v["haLeadMs"], v["haOfferMs"], v["haCpuMs"]),
                         (75, 3, .04, .5))
        self.assertEqual((v["hudTotalMs"], v["outsideMs"]), (3, 26))
        with self.assertRaisesRegex(ValueError, "Mixed HUD"):
            analyze([dict(r, haChecked=i) for i,r in enumerate(rows)], 0, 1)
        rows[-1]["haWrong"] = 1
        with self.assertRaisesRegex(ValueError, "did not match"):
            analyze(rows, 0, 1)

    def test_misleading_intervals_rejected(self):
        for key, value, error in (("coOverflow", 1, "Partial command"),
                                  ("pcNestedUs", 11000, "Overlapping"),
                                  ("pcCommandUs", 53000, "Overlapping"),
                                  ("pcPosts", 0, "Counter reset")):
            rows = observations()
            rows[-1][key] = value
            with self.subTest(counter=key), self.assertRaisesRegex(ValueError, error):
                analyze(rows, 0, 1)


if __name__ == "__main__":
    unittest.main()
