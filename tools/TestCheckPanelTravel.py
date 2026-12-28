"""Synthetic positive and negative traces for the panel travel check."""
import unittest

from CheckPanelTravel import audit, passes


def picture(ms, layers=0, **custom):
    row = dict(ms=ms, packet=ms, layers=layers, stored=layers, paint=ms,
               panel={0: 0, 1: 1, 2: 2, 5: 3, 6: 3}[layers], kind=35, ray=1,
               opacity=1, staged=1, projected=0, geometry=1, x=.2, y=.8)
    row.update(custom)
    return row


def trip(layer=1):
    return [picture(1, 5), picture(2, layer), picture(3, stored=layer, paint=2),
            picture(4, stored=layer, paint=2, staged=0, projected=1),
            picture(5, stored=layer, paint=2, staged=0, projected=1, opacity=.5),
            picture(6, staged=0, projected=1, opacity=0, ray=0, x=-1, y=-1)]


class PanelTravel(unittest.TestCase):
    def test_arrives(self):
        for layer in (1, 2):
            data = audit(trip(layer))
            self.assertTrue(passes(data, int(layer == 1), int(layer == 2)))
            self.assertEqual(data["arrivals"][0]["covered"], 1)
            self.assertEqual(data["visible_hands"], 5)
            self.assertFalse(passes(data, 1, 1))

    def test_stereo_character_and_fallback(self):
        rows = trip()
        rows[0] = picture(1, 6)
        report = audit(rows)
        self.assertTrue(passes(report, 1, 0, True))
        self.assertEqual(report["stereo_portrait"], 1)
        self.assertTrue(passes(audit(trip()), 1, 0))
        self.assertFalse(passes(audit(trip()), 1, 0, True))
        self.assertFalse(passes(audit(rows[1:]), 1, 0, True))
        for event in (picture(1, 5), picture(1, 6, paint=0), picture(1, 6, stored=5),
                      picture(1, 6, staged=0), picture(1, panel=3), picture(1, 6, panel=2)):
            self.assertFalse(passes(audit([event] + rows), 1, 0, True))
        self.assertTrue(passes(audit([picture(0, 1), picture(1, 6)]), 0, 0, True))

    def test_empty_at_start_only(self):
        empty = picture(0, kind=0, ray=0, x=-1, y=-1)
        self.assertTrue(passes(audit([empty] + trip()), 1, 0))
        self.assertFalse(passes(audit([empty]), 0, 0))
        self.assertFalse(passes(audit(trip() + [dict(empty, ms=7)]), 1, 0))

    def test_lost_pointer_including_unclassified_loading(self):
        for params in (dict(ray=0), dict(x=-1), dict(x=1), dict(y=float("nan"))):
            rows = [picture(0, panel=1, **params)] + trip()
            self.assertFalse(passes(audit(rows), 1, 0))

    def test_cannot_certify_flat_world_mixed_packets_or_truncated_arrival(self):
        for delta in (dict(kind=36), dict(stored=0), dict(paint=3), dict(opacity=.95),
                      dict(staged=0)):
            rows = trip()
            rows[2].update(delta)
            self.assertFalse(passes(audit(rows), 1, 0))
        self.assertFalse(passes(audit(trip()[:3]), 0, 0))
        rows = trip()
        rows[1]["paint"] = 1
        self.assertFalse(passes(audit(rows), 1, 0))

    def test_held_map_cannot_fade_back_in(self):
        rows = trip(2)
        rows[2]["opacity"] = .01
        rows[3]["opacity"] = .86
        data = audit(rows)
        self.assertEqual(data["arrivals"][0]["exposed"], 0)
        self.assertEqual(data["map_reversals"], 1)
        self.assertFalse(passes(data, 0, 1))

    def test_new_map_picture_allows_new_fade(self):
        rows = trip(2)
        rows.insert(2, picture(2, stored=2, paint=2, opacity=.1))
        rows.insert(3, picture(2, 2))
        self.assertTrue(passes(audit(rows), 0, 1))

    def test_bad_trace_is_not_a_pass(self):
        for values in (dict(ms=-1), dict(layers=4), dict(opacity=float("nan"))):
            rows = trip()
            rows[2].update(values)
            with self.assertRaises(ValueError):
                audit(rows)


if __name__ == "__main__":
    unittest.main()
