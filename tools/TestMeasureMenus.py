"""Ordinary log fixtures, no game or device required."""
import unittest
if __package__:
    from .MeasureMenus import read
else:
    from MeasureMenus import read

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

class Reports(unittest.TestCase):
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
