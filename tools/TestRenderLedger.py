"""End-to-end tests for the local counter journal reader."""
from pathlib import Path
import sqlite3
import tempfile
import unittest
import RenderLedger as ledger


def record(part=1,session=42,legacy=False,**fields):
    head=["W",1,session,part]+[1 if k=="frames" else 0 for k in ledger.WINDOW]
    data=dict(vs="8d",ps="8f",state=(4<<2)|256,calls=1,armed_calls=1,
              surface=1,resolved=1,material=1,prepared=1,left_eye=1,right_eye=1,both=1)
    data.update(fields)
    keys=ledger.FIELDS[:-len(ledger.ASSOCIATIONS)] if legacy else ledger.FIELDS
    draw=["D"]+[data.get(k,0) for k in keys]
    end=["E",session,part,1]
    return "".join("\t".join(map(str,r))+"\n" for r in (head,draw,end))


class Ledger(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.db=sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.turn=0

    def scan(self,*files):
        paths=[]
        for data in files:
            self.turn+=1
            p=self.root/f"{self.turn}.tsv"
            p.write_bytes(data.encode("utf-8"))
            paths.append(p)
        return ledger.scan(paths,self.db)

    def test_duplicate_and_rotation(self):
        first=record(legacy=True)
        current=record(3,tagged=35,severe=12,central_error=5)
        for _ in range(2):
            w,g,_,s=self.scan(current,first,first,current)
            self.assertEqual([a["part"] for a in w],[1,3])
            self.assertEqual(s["journal_issues"],{"missing_windows":1})
            self.assertEqual(len(g),1)
            self.assertEqual(g[0]["calls"],2)
            self.assertEqual(g[0]["priority"],"compare overlap")
            self.assertEqual(g[0]["central_error"],5)
            self.assertEqual(s["nearest_surface_candidates"]["tagged"],35)
        self.assertEqual(s["new_windows"],0)
        _,g,_,s=self.scan(record(3,severe=99))
        self.assertEqual(s["journal_issues"]["conflicting_windows"],1)
        self.assertEqual(g[0]["severe"],12)

    def test_interrupt_and_resume(self):
        partial=record().split("E\t")[0]
        w,_,_,s=self.scan(partial)
        self.assertFalse(w)
        self.assertEqual(s["journal_issues"]["incomplete"],1)
        w,g,_,s=self.scan(record(),partial+record(2))
        self.assertEqual(len(w),2)
        self.assertEqual(g[0]["priority"],"verify pixels")
        self.assertIsNone(g[0]["severe_fraction"])

    def test_malformed_windows(self):
        _,groups,_,s=self.scan(record(calls=2),record(2,armed_calls=2),record(3,ps="not hex"),
            record(4,vs="f"*17),record(5,tagged=-1),record(6,session=2**63),
            record(7).replace("E\t42\t7\t1","E\t42\t7\t2"),record(8,state=2**32),
            record(9).replace("D\t8d","D\té"))
        self.assertFalse(groups)
        self.assertEqual(s["journal_issues"]["invalid"],9)

    def test_creation_is_not_visibility(self):
        head=["W",1,123,1]+[0]*len(ledger.WINDOW)
        a=["A","8f",1,1024,23,1,1,1,8,20480,0,16384,4096,3,1]
        j="".join("\t".join(map(str,r))+"\n" for r in (head,a,["E",123,1,1]))
        _,g,_,s=self.scan(j,j)
        self.assertFalse(g)
        self.assertFalse(s["frames"]["frames"])
        p=ledger.program_catalog(self.db,g,[])
        self.assertEqual(len(p),1)
        self.assertEqual(p[0]["created"],1)
        self.assertTrue(p[0]["screen_candidate"])
        self.assertFalse(p[0]["matched_draw"])
        self.assertEqual(p[0]["texture_reads"],"t12 t14")
        _,g,_,_=self.scan(record())
        p=ledger.program_catalog(self.db,g,[])
        self.assertEqual((p[0]["vr_calls"],p[0]["both_eyes"]),(1,1))
        _,_,_,s=self.scan(j.replace("A\t8f","A\t0"),j.replace("A\t8f\t1","A\t8f\t2"),
                          j.replace("20480\t0","20480\t2"),j.replace("4096\t3","4096\t17"))
        self.assertEqual(s["journal_issues"]["invalid"],4)

    def test_desktop_population(self):
        w=["W",1,123,1]+[int(k in ("frames","desktop")) for k in ledger.WINDOW]
        c=["C","8d","8f",272,1,5,5,1,1,1]
        j="".join("\t".join(map(str,r))+"\n" for r in (w,c,["Q",5],["E",123,1,2]))
        _,g,_,s=self.scan(j,j)
        self.assertEqual(s["journal_issues"],{"lost_programs":5})
        self.assertFalse(g)
        d=ledger.desktop_catalog(self.db,g)[0]
        self.assertEqual((d["calls"],d["sessions"],d["vr_commands"]),(5,1,None))
        _,g,_,_=self.scan(record())
        self.assertEqual(ledger.desktop_catalog(self.db,g)[0]["vr_both"],1)
        _,_,_,s=self.scan(j.replace("\t272\t1","\t272\t3"),j.replace("\t272\t1\t5","\t272\t1\t3"),
                          j.replace("\t272\t1","\t4294967296\t1"),j.replace("Q\t5","Q\t-1"))
        self.assertEqual(s["journal_issues"]["invalid"],4)

    def test_eye_counts_can_lag(self):
        _,groups,_,_=self.scan(record(both=0,right_eye=0))
        self.assertEqual(groups[0]["priority"],"eye mismatch")
        _,groups,_,_=self.scan(record(2,calls=0,surface=0,armed_calls=0,resolved=0,
                                    material=0,prepared=0,left_eye=0))
        self.assertEqual(groups[0]["priority"],"verify pixels")
        self.assertEqual(groups[0]["one_eye"],0)

    def test_ranking(self):
        _,g,_,_=self.scan(record(1,vs="1",brief=1,unstaged=1),
                          record(2,vs="2",surface=0,position=1),
                          record(3,vs="3",material=0),
                          record(4,vs="4",surface=0,streams=1),
                          record(5,vs="5",state=0),
                          record(6,vs="6",state=1<<31))
        self.assertEqual({r["priority"] for r in g},
            {"brief miss","source depth only","material","streams","screen or untested","no color"})

    def test_hidden(self):
        frames=[ledger.spatial([101,9,5,12,51,400,eye,9216,9216,6000,700,570,400,100,235,65,
                                14,110,20,1,100,5,121]) for eye in (11,12)]
        counts=ledger.summarize(frames)
        for eye in ("hidden_left","hidden_right"):
            self.assertEqual(counts[eye]["gap_fraction"],round(65/300,6))
            self.assertEqual(counts[eye]["center_gap_fraction"],round(20/110,6))
            self.assertEqual(counts[eye]["close_gap_fraction"],.05)
            self.assertEqual(counts[eye]["up"]["measured"],300)
            self.assertEqual(counts[eye]["level"]["samples"],0)
            self.assertIsNone(counts[eye]["down"]["gap_fraction"])
        self.assertEqual(frames[0]["camera_elevation_deg"],30)
        self.assertEqual(frames[0]["pitch_deg"],51)
        for tail in ([0]*14+[182], [0]*4+[5]+[0]*10):
            with self.assertRaises(ValueError):
                ledger.spatial([0]*6+[12,9216]+tail)

    def test_bad_grid(self):
        with self.assertRaises(ValueError):
            ledger.spatial([0]*23)
        data=ledger.spatial([0]*6+[6,9216]+[0]*15)
        self.assertEqual(data["stage"],"composite")


if __name__=="__main__":
    unittest.main()
