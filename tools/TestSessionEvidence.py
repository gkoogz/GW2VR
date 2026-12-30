import hashlib
import unittest

from SessionEvidence import coverage, isolate, starts

WORLD = b"Game phase world, was loading. Tick age 0 ms, own link 1, world drawn 1, interface drawn 1, map 375, cursor 1.\n"
TAKE = b"2026-12-30 00:43:00.100 [INFO] Timing worker. Take 1, map 375, target 375, current 1.\n"


class SessionEvidenceTest(unittest.TestCase):
    def test_old_launch_cannot_supply_map(self):
        prefix = WORLD + TAKE
        meta = dict(previousLogBytes=len(prefix), previousLogSha256=hashlib.sha256(prefix).hexdigest().upper())
        with self.assertRaises(ValueError):
            starts(isolate(prefix + TAKE, meta), 375)
        self.assertEqual(starts(isolate(prefix + WORLD + TAKE, meta), 375), ["2026-12-30 00:43:00.100"])

    def test_rotated_log(self):
        meta = dict(previousLogBytes=5, previousLogSha256=hashlib.sha256(b"hello").hexdigest())
        for s in (b"he", b"HELLO" + WORLD + TAKE):
            with self.assertRaises(ValueError):
                isolate(s, meta)

    def test_transit(self):
        transit = WORLD.replace(b"375", b"1509")
        sequence = transit + b"Game phase loading, was world.\n" + WORLD + TAKE
        self.assertEqual(len(starts(sequence, 375)), 1)
        with self.assertRaises(ValueError):
            starts(transit + TAKE, 375)
        with self.assertRaises(ValueError):
            starts(WORLD + TAKE + transit, 375)

    def test_coverage_counts_only_submitted_views(self):
        sample = dict(projected=1, outside=5, interior=1)
        no_sample = dict(projected=0, outside=4, interior=2)
        self.assertEqual(coverage([sample, no_sample, dict(sample, outside=0, interior=0)]),
                         dict(sampledRays=4096, outsideRays=5, interiorRays=1, edgeFrames=1))
        for rows in ([no_sample], [dict(sample, outside=0)], [dict(sample, outside=2049)]):
            with self.assertRaises(ValueError):
                coverage(rows)

    def test_current_and_order(self):
        for bad in (TAKE.replace(b"current 1", b"current 0"), TAKE.replace(b"target 375", b"target 1509"),
                    TAKE.replace(b"map 375", b"map 1509"), TAKE.replace(b"Take 1", b"Take 2"), TAKE + TAKE):
            with self.assertRaises(ValueError):
                starts(WORLD + bad, 375)
        with self.assertRaises(ValueError):
            starts(WORLD + b"Game phase loading, was world.\n" + TAKE, 375)
