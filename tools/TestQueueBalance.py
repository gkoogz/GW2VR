import unittest

from QueueBalance import balance


def trial(limit=28, sleeps=6, attempts=22):
    groups = dict(display=[dict(ms=2, wait=4)]*78 + [dict(ms=2, wait=11), dict(ms=2, wait=14)],
                  fresh=[{}]*31, repeat=[{}]*8)
    post = dict(posts=35, PostFlushN=attempts, PostYieldN=sleeps,
                PostFlushMs=.12 if attempts else 0, PostYieldMs=.36 if sleeps else 0)
    return limit, groups, post, 80, 1


class QueueBalanceTest(unittest.TestCase):
    def test_start_and_end_are_distinct(self):
        stats = balance(*trial())
        self.assertEqual((stats["lateStart"], stats["overPeriod"]), (1, 2))
        self.assertEqual((stats["freshIssued"], stats["repeatIssued"]), (31, 8))
        self.assertAlmostEqual(stats["sleepPct"], 100*6/35)
        self.assertEqual(stats["wait90"], 4)

    def test_no_false_sleep(self):
        self.assertEqual(balance(*trial(1,0))["yieldMs"], 0)
        self.assertEqual(balance(*trial(0,0,0))["flushMs"], 0)
        for args in [(0,1,1), (1,3,3), (28,0,0), (29,1,3), (30,5,4), (30,5,40)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                balance(*trial(*args))

    def test_waiting_clock_does_not_charge_pickup(self):
        args = trial()
        args[2].update(PostServiceN=6, PostServiceMs=.4, PostPickupN=3, PostPickupMs=.02)
        result = balance(*args)
        self.assertEqual((result["serviceN"], result["earlyN"], result["pickupMs"]), (6, 3, .02))
        self.assertAlmostEqual(result["yieldMs"], .76)
        for invalid in (0, 7):
            args[2]["PostServiceN"] = invalid
            with self.assertRaisesRegex(ValueError, "serviced wait"):
                balance(*args)

    def test_no_false_display_rate(self):
        for failure in ("empty", "gap", "repeat"):
            args = trial()
            if failure == "empty":
                args[1]["empty"] = [{}]
            elif failure == "gap":
                del args[1]["display"][0:25]
            else:
                args[1]["fresh"].clear()
            with self.assertRaises(ValueError):
                balance(*args)

    def test_old_log_has_no_evidence_of_flush_duration(self):
        limit, groups, _, hz, seconds = trial(53)
        self.assertNotIn("flushMs", balance(limit, groups, {"posts": 19}, hz, seconds))


if __name__ == "__main__":
    unittest.main()
