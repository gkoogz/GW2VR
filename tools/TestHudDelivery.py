"""Aggregate checks for the HUD delivery reader. No player log required."""
import unittest

from HudDelivery import analyze


def start(n):
    return f"GW2VR 0.9.51.{n} starts on its own."


def old(ui, submitted, ready, misses):
    return (f"True VR interface. HUD {ui}, UI {ui}, submitted {submitted}, masks {submitted}, "
            f"ready {ready}, rejected 0, frames with labels 0, maximum 0.",
            f"HUD controls. Completed windows 0, missed {misses}. Globes 0, symbols 0.")


def delivery(n, original=0, expired=0, direct=None, fmt=87):
    if direct is None:
        direct = n - original
    return (f"HUD delivery. UI {n+expired}, submitted {n}, ready {max(0,n-1)}, rejected 0. "
            f"Direct {direct}, compared 0, original {original}, missed {expired}. "
            f"Missing {original}, device 0, size 0, format 0, copy 0, expired {expired}. "
            f"Separate 0, reordered 0, last formats 87/{fmt}.")


def parse(*messages):
    return analyze(f"2027-01-01 12:00:00.000  [GW2 VR]  [INFO]  {m}" for m in messages)


class TestHudDelivery(unittest.TestCase):
    def test_legacy_vanished(self):
        p = parse(start(42), *old(1,0,0,1), *old(489,0,0,489))
        self.assertEqual(p["stalled"][0]["ui"], 488)
        self.assertEqual(p["lateLoss"], [2])

    def test_legacy_hidden_by_partial_progress(self):
        p = parse(start(42), *old(1,0,0,1), *old(526,21,13,505))
        self.assertEqual(p["lateLoss"], [2])
        self.assertFalse(p["stalled"])

    def test_fallback_is_delivery(self):
        p = parse(start(43), delivery(1), delivery(250,249,1,fmt=28))
        self.assertEqual((p["progressingWindows"],p["resets"],p["lateLoss"]), (1,0,[]))
        self.assertEqual(p["latest"]["original"],249)

    def test_restart_and_private_data(self):
        p = parse(start(42), *old(500,0,0,500), start(43), "ignore secret",
                  delivery(11), *old(500,0,0,500), delivery(1), delivery(1), delivery(25))
        self.assertEqual((p["reports"],p["resets"],p["activeWindows"]), (4,1,1))
        self.assertFalse(p["stalled"] or p["invalid"] or p["lateLoss"])
        self.assertNotIn("secret",str(p))

    def test_incomplete(self):
        self.assertEqual(parse(delivery(1))["reports"],0)
        self.assertEqual(parse(start(43),delivery(1))["activeWindows"],0)
        self.assertEqual(parse(start(43),delivery(1,direct=3))["invalid"],1)
        self.assertEqual(parse(start(43),"HUD delivery. partial")["invalid"],1)


if __name__=="__main__":
    unittest.main()
