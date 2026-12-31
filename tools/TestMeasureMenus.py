"""Ordinary log fixtures, no game or device required."""
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
if __package__:
    from .MeasureMenus import read,records
else:
    from MeasureMenus import read,records

def row(s,channel='GW2 VR',time='19:53:55.386'):
    return f'2026-12-30 {time}  [{channel}]        [INFO]      {s}\r\n'

START=row('GW2VR 0.9.51.27 starts on its own.','Host')
BEFORE=row('True VR interface. HUD 90, UI 90, submitted 90, masks 90, ready 78, rejected 1, '
           'frames with labels 2, maximum simultaneous labels 1. Native range quads 27, placed 2. '
           'Compass frames 77, dark source 0. Modals 17, max decode age 32 ms. '
           'Newer packets queued 10, advanced 8, fallback 0, busy writer 0.')
AFTER=row('HUD depth. Frames with menus 21, confirmations 10, most simultaneous panels 2. '
          'Changed window targets 1. Window reads deferred 5.')
CLICK=row('Right clicks. Watched for a menu 1, seen open 1, seen closed 1, head camera waited 109 frames. '
          'Cursor polls during a click 4, free 3, moved to the hover 1. Already open on entry 1.')

HOLD=row('Right holds. Reserved 9, taps 2, unarmed 0, other button or modifier 0, busy 0, '
         'other cursor capture 0. Began on interface 0 (of these beside its text 0), world 9 '
         '(of these with no picture to ask 1). Not a click: moved 7, cursor moved 0, too long 0 '
         '(longest 0 ms), not isolated 0, queue 0. Turn inside click tolerance 1.')

PROOF=row('Dialog depth. Shape 6, tiles 4. Flat primary 1, missing list 0, page 1, shape 3, '
          'bounds 0, ink 2. Drops 4, one-frame dips 2.')
CROSS=PROOF.rstrip()+' Late lists 40, framed decisions with veil 7, without 2. Flat at entry 2, prior unknown 1.\r\n'

class Reports(unittest.TestCase):
    def test_cross_table(self):
        self.assertNotIn('listed',read([START,BEFORE,AFTER,PROOF])['groups'][0]['proof'])
        r=read([START,BEFORE,AFTER,CROSS])
        p=r['groups'][0]['proof']
        self.assertEqual((p['dimmedShape'],p['plainShape'],p['flatEntry'],p['flatUnknown']),(7,2,2,1))
        for old,new in [('with veil 7','with veil 5'),('with veil 7','with veil 18'),
                        ('without 2','without 62'),('lists 40','lists 8'),('lists 40','lists 79'),
                        ('entry 2','entry 3'),('unknown 1','unknown 2')]:
            broken=read([START,BEFORE,AFTER,CROSS.replace(old,new)])
            self.assertEqual(broken['invalid'],1)
            self.assertIsNone(broken['groups'][0]['proof'])

    def test_shape_without_detected_dimmer(self):
        pair=[START,BEFORE.replace('Modals 17','Modals 0'),AFTER.replace('confirmations 10','confirmations 0')]
        plain=row('Dialog depth. Shape 0, tiles 0. Flat primary 0, missing list 0, page 0, shape 0, '
                  'bounds 0, ink 0. Drops 0, one-frame dips 0. Late lists 1, framed decisions with veil 0, '
                  'without 1. Flat at entry 0, prior unknown 0.')
        r=read([*pair,plain])
        self.assertEqual((r['invalid'],r['unpaired'],r['groups'][0]['proof']['plainShape']),(0,0,1))
        self.assertEqual(read([*pair,plain.replace('without 1','without 0')])['invalid'],1)
        self.assertIsNone(read([*pair,plain,*pair[1:]])['groups'][0]['proof'])

    @staticmethod
    def next_sample():
        later=BEFORE.replace('19:53:55','19:54:05').replace('ready 78','ready 85').replace('Modals 17','Modals 22')
        relief=AFTER.replace('19:53:55','19:54:05').replace('confirmations 10','confirmations 14')
        return [later,relief]

    def test_rotation_inside_pair(self):
        with TemporaryDirectory() as temp:
            p=Path(temp)
            for name,body in [('GW2VR.2.log',START+BEFORE+AFTER),('GW2VR.1.log',START+BEFORE),
                              ('GW2VR.log',AFTER+''.join(self.next_sample())+'secret')]:
                (p/name).write_bytes(body.encode())
            r=read(records([p]),intervals=True)
            self.assertEqual((r['reports'],r['unpaired']),(2,0))
            self.assertEqual(r['intervals'],[dict(group=0,endReport=2,ms=10000,ready=7,menu=0,modal=5,prompt=4)])
            self.assertNotIn('secret',str(r))
            self.assertNotIn('intervals',read(records([p])))

    def test_intervals_require_a_valid_pair(self):
        later=self.next_sample()
        for middle,tail in [([row('Game phase loading, was world.')],later),
                            ([row('True VR interface. malformed')],later),
                            ([BEFORE,CLICK],later),([AFTER],later),
                            ([],[s.replace('19:54:05','19:54:15') for s in later]),
                            ([],[s.replace('ready 85','ready 80') for s in later]),
                            ([],[s.replace('confirmations 14','confirmations 16') for s in later])]:
            r=read([START,BEFORE,AFTER,*middle,*tail],intervals=True)
            self.assertEqual(r['intervals'],[])
        self.assertEqual(read([START,BEFORE,AFTER,*later,START],intervals=True)['intervals'],[])

    def test_dialog_matching(self):
        r=read([START,BEFORE,AFTER,PROOF])
        p=r['groups'][0]['proof']
        self.assertEqual((p['byShape'],p['ink'],p['oneFrame']),(6,2,2))
        self.assertIsNone(read([START,BEFORE,AFTER,PROOF,BEFORE,AFTER])['groups'][0]['proof'])
        self.assertEqual(read([START,BEFORE,AFTER,PROOF,PROOF])['unpaired'],1)
        self.assertEqual(read([START,BEFORE,AFTER,CLICK,PROOF])['unpaired'],1)
        self.assertEqual(read([START,BEFORE,AFTER,PROOF.replace('55.386','56.388')])['unpaired'],1)
        self.assertEqual(read([START,BEFORE,AFTER,START,PROOF])['unpaired'],1)

    def test_dialog_false_attribution(self):
        for change in ('Shape 6','shape 3','ink 2','Drops 4','dips 2','19:53:55'):
            r=read([START,BEFORE,AFTER,PROOF.replace(change,change[:-1]+'9')])
            self.assertEqual(r['invalid']+r['unpaired'],1)
            self.assertIsNone(r['groups'][0]['proof'])
            self.assertEqual(r['reports'],1)
        self.assertIsNone(read([START,BEFORE,AFTER,PROOF.rstrip()])['groups'][0]['proof'])

    def test_turns_are_not_panel_checks(self):
        r=read([START,HOLD,HOLD])
        self.assertEqual(r['holdReports'],2)
        self.assertIsNone(r['clicks'])
        self.assertEqual((r['holds']['world'],r['holds']['interface'],r['holds']['moved']),(9,0,7))
        self.assertEqual(r['holds']['taps'],2)
        self.assertIsNone(read([START,HOLD,START])['holds'])
        broken=read([START,HOLD,CLICK,HOLD.replace('taps 2','taps ?')])
        self.assertEqual((broken['holds'],broken['invalid'],broken['clicks']['opened']),(None,1,1))

    def test_boundary_without_decrease(self):
        # A hidden HUD may have caught up between periodic snapshots.
        for reason,msg in [('phase','Game phase loading, was world.'),
                           ('state','Render state orbit, selected True VR Orbit, paused 0.'),
                           ('stereo','OpenXR stereo active at 1000 x 1000 per eye.')]:
            r=read([START,BEFORE,AFTER,row(msg+' private details'),BEFORE,AFTER.replace('menus 21','menus 23')])
            a,b=r['groups']
            self.assertEqual((a['last']['menu'],b['first']['menu'],b['boundary']),(21,23,reason))
            self.assertNotIn('private details',str(r))

    def test_boundaries_cannot_complete_prior_sample(self):
        r=read([START,BEFORE,row('Game phase map, was world.'),AFTER])
        self.assertEqual((r['reports'],r['unpaired']),(0,2))

    def test_latest(self):
        r=read([START,BEFORE,AFTER,CLICK,START])
        self.assertEqual((r['version'],r['reports'],r['clicks']),('0.9.51.27',0,None))
        self.assertRaises(ValueError,read,[BEFORE,AFTER])
        self.assertRaises(ValueError,read,[START.replace('[Host]','[GW2 VR]')])
        self.assertRaises(ValueError,read,[START,BEFORE,AFTER,START.replace('0.9.51.27','unknown')])

    def test_counts_not_events(self):
        r=read([START,BEFORE,AFTER,CLICK,BEFORE,AFTER,CLICK])
        a,=r['groups']
        self.assertEqual((a['samples'],r['reports'],a['last']['menu'],a['last']['prompt']),(2,2,21,10))
        self.assertEqual((r['gestureReports'],r['clicks']['opened'],r['clicks']['inherited']),(2,1,1))

    def test_no_matching_a_stale_header(self):
        for other in (AFTER.replace('55.386','57.000'),AFTER.replace('55.386','55.385')):
            self.assertEqual(read([START,BEFORE,other])['reports'],0)
        self.assertEqual(read([START,BEFORE,CLICK,AFTER])['reports'],0)
        self.assertEqual(read([START,BEFORE,AFTER.rstrip()])['reports'],0)
        self.assertEqual(read([START,AFTER])['unpaired'],1)
        self.assertEqual(read([START,BEFORE,AFTER.replace('confirmations 10','confirmations 18')])['invalid'],1)

    def test_resets(self):
        r=read([START,BEFORE,AFTER,BEFORE,AFTER.replace('menus 21','menus 9'),
                row('VR capture stopped. ...'),BEFORE,AFTER])
        self.assertEqual((len(r['groups']),r['stops']),(3,1))

    def test_bad_timestamp(self):
        self.assertEqual(read([START,BEFORE,AFTER.replace('19:53','19:71')])['invalid'],1)

    def test_old_reader_and_redaction(self):
        old=AFTER.split(' Window reads')[0]+'\n'
        private='do not export this text'
        r=read([START,row(private),row(private,'Host'),BEFORE,old,
                CLICK.split(' Already open')[0]+'\r\n',CLICK.replace('[GW2 VR]','[Host]')])
        self.assertNotIn(private,str(r))
        self.assertIsNone(r['groups'][0]['last']['deferred'])
        self.assertIsNone(r['clicks']['inherited'])
        self.assertEqual(r['gestureReports'],1)

if __name__=='__main__':unittest.main()
