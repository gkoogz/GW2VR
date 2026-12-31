"""Portable tests for source_uses.py. Raw measurement folders are unnecessary."""
from __future__ import annotations

from copy import deepcopy
from pathlib import Path
import json
import sys
from types import SimpleNamespace as NS
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
import source_uses as u


def projection(sid, start, finish, sample):
    return NS(sdScene=sid, sdBegan=start, sdSealed=finish, sdRead=finish+1,
              sdPublished=finish+2, sdPicked=finish+3, sdUploaded=finish+4,
              sdBuilt=finish+5, sdJoined=finish+6, submit=finish+8, adSample=sample)


def job(i, a, b, *, vertices=0, poses=0, hud=0):
    return NS(id=i, issued=a, finished=b, start=a+101, end=b+101, shift=100,
              vertices=vertices, poses=poses, hudN=hud)


class Clocks(unittest.TestCase):
    def test_weighted_age(self):
        # At t=10 the visible scene was 9 ms old. 10 ms later a new scene
        # was already 2 ms old. Its 30 ms interval is split in the trace.
        rows = [NS(scene=k,submit=t,sdBegan=a) for k,t,a in
                ((1,10,1),(2,20,18),(2,25,18),(3,50,44))]
        self.assertEqual(u.weighted_age(rows), (16.25,3.75,12.5))
        self.assertEqual(u.weighted_age([rows[0],rows[1],rows[-1]]), u.weighted_age(rows))
        with self.assertRaises(ValueError):
            u.weighted_age([rows[0],rows[0],rows[1]])

    def test_clock_guard_and_zero_drops(self):
        j = NS(issued=1,handed=2,finished=3,seen=9,shift=100,start=101,end=109,
               eye=0,kind=0,twice=0,duplicates=0)
        self.assertEqual(u.calibrate(j),(1,9))
        for shift in [0,99.5,100.5]:
            j.shift = shift
            with self.assertRaises(ValueError):
                u.calibrate(j)
        for bad in [b'', b'# dropped 1\n', b'# dropped 0\n0\n']:
            with self.assertRaises(ValueError):
                list(u.rows(b'eye\n0\n'+bad,'eye',ledger=True))

    def test_source_needs_both_ends(self):
        jobs = [job(1,10,20),job(2,30,40)]
        find = u.contained(jobs)
        self.assertEqual(find(9.999,20.001),jobs[:1])
        self.assertEqual(find(12,21),[])
        self.assertEqual(find(22,24),[])
        nearby = [job(3,10,20),job(4,20.001,32)]
        self.assertEqual(len(u.contained(nearby)(20,20)),2)

    def test_nonselected_does_not_imply_unused(self):
        jobs = [job(i,10*i,10*i+8,poses=int(i==3),vertices=int(i==4)) for i in range(1,8)]
        visible = [projection(1,21,25,31),projection(2,51,54,51),projection(4,71,75,71)]
        joined, poses, role, evidence = u.source_index(visible,jobs)
        self.assertEqual(list(joined),[2,5,7])
        self.assertEqual(role,{1:'edge',2:'world',3:'candidate',4:'ambiguous',
                               5:'world',6:'gap',7:'world'})
        self.assertIn(3,poses)
        self.assertFalse(u.no_recorded_activity(jobs[2],poses))
        self.assertEqual(evidence['worlds'],3)
        broken = projection(1,21,24,31)
        with self.assertRaises(ValueError):
            u.source_index(visible+[broken],jobs)

    def test_overlap_union_includes_zero_and_ambiguous(self):
        self.assertEqual(u.union_ms([(2,5),(3,7),(7,8),(4,5),(9,9)]),6)
        self.assertAlmostEqual(u.union_ms([(2,5),(4,8)],.8),4.4)
        # One relevant pair and one zero, plus a left-censored pair.
        g = [job(1,1,7,poses=1),job(2,9,13),job(3,15,18)]
        workers = [job(7,-4,1),job(8,3,20),job(9,25,29)]
        role = {1:'candidate',2:'ambiguous',3:'world'}
        found, stats = u.opportunity(workers,g,role,{1},{8:1,9:1},0,36)
        self.assertEqual(stats['edge'],1)
        self.assertEqual(stats['n'],2)
        self.assertEqual(stats['nonzero'],1)
        self.assertEqual(stats['candidateMs'],2)
        self.assertEqual(stats['upperMs'],4)
        self.assertEqual(stats['cap1PerJobMs'],1)
        self.assertEqual(stats['noRecordedActivityMs'],0)
        self.assertEqual(stats['noLinkedPoseMs'],0)
        self.assertNotIn(7,found)

    def test_fixed_first_cannot_advance_on_early_completion(self):
        self.assertEqual(u.gate_pass(20,45,19),0)
        self.assertEqual(u.gate_pass(42,40,8),2)
        self.assertEqual(u.gate_pass(42,40,1),1)

    def test_unknown_layout_is_not_an_empty_screen(self):
        self.assertIsNone(u.direct_hud([NS()]))
        rows = [NS(hudN=1,hudLayout=layout,hudFlags=8,hudHistory=1) for layout in (0,3,9,25,26)]
        h = u.direct_hud(rows)
        self.assertEqual([h[k] for k in ('noResult','rejected','accepted','withLabels','modal')],[1,1,3,2,1])
        self.assertEqual(h['namePass'],5)


class Records(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        f = HERE/'source-uses.jsonl'
        if not f.is_file():
            f = HERE.parent/'events'/'source-uses.jsonl'
        cls.records = [json.loads(x) for x in f.read_text(encoding='utf-8').splitlines()]

    def test_published_digest_and_condition_boundaries(self):
        self.assertEqual([r['id'] for r in self.records], ['U092','U095','U096'])
        for d,record in zip((92,95,96),self.records):
            u.validate(record,d)
        base = [o['windows'][0] for r in self.records for o in r['observations'] if o['arm']=='A']
        self.assertEqual(sum(w['schedule']['n'] for w in base),2557)
        self.assertEqual(sum(w['schedule']['readyBeforeFirst'] for w in base),2557)
        self.assertTrue(all(w['schedule']['passFullUpperMs']==0 for w in base))
        self.assertEqual(min(w['schedule']['slackMinMs'] for w in base),5.26)
        self.assertTrue(all(w['overlap']['candidateTrimMs']>1 for w in base))
        self.assertTrue(all(o['windows'][0]['consumers']['noRecordedActivity']==0
                            for r in self.records for o in r['observations']))
        self.assertGreater(self.records[1]['contrasts'][0]['change']['candidateMs'],0)
        self.assertLess(self.records[1]['contrasts'][1]['change']['candidateMs'],0)
        self.assertTrue(all(x['change']['actorBlendAge95']>0 for x in self.records[0]['contrasts']))

    def test_changed_numeric_result_and_wrong_association(self):
        r = deepcopy(self.records[0])
        r['observations'][0]['logDeltas']['prefetch'] += 1
        with self.assertRaisesRegex(ValueError,'Published output'):
            u.validate(r,92)
        with self.assertRaisesRegex(ValueError,'identity'):
            u.validate(self.records[1],96)


if __name__=='__main__':
    unittest.main()
