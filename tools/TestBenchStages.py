"""In-memory fixtures for the simulator-only stage transport and diagnostic reader."""
from copy import deepcopy
from dataclasses import replace
from pathlib import Path
import unittest
from unittest.mock import patch

import BenchPlan as plan
import BenchStages as stage
from BenchReport import compare, decide
from BenchScore import measure

FULL = ("lit carry opaque planes lamps halves newHalf readHalf split surface pose fx refraction "
        "late predicate shared nameCopy mirrorView backgroundView depthView scatter").split()


def sample(arm="B", serial=5, start=100., flags=FULL, ties=False, side=3036):
    has = set(flags)
    bits = sum(stage.BIT[k] for k in has)
    half = side//2 if "halves" in has else 0
    ref = 21504 if "refraction" in has else 0
    late = 16384 if "late" in has else 0
    eyes = tuple(stage.Eye(i,side,side,bits,half,half,ref,int(bool(ref)),late,int(bool(late))) for i in (0,1))
    marks = [(100,start)]
    for i in (0,1):
        seq = [1] + ([] if i else [2,3,4,5,6]) + [7,8,9,10,11,12,13]
        seq += ([14,15] if ref else []) + [16,17] + ([18] if late else []) + [19,20,23,21]
        for k in seq:
            t = marks[-1][1]
            child = []
            if arm=="B" and k==11 and "carry" in has:
                child = [104]
            if arm=="B" and k==13:
                if "newHalf" in has:
                    child += [101]
                if "split" in has and "carried" not in has:
                    child += [102,103]
            marks.extend((c,t if ties else t+.04*n) for n,c in enumerate(child,1))
            marks.append((k,t+.15))
    return stage.Pair(serial,True,eyes,tuple(marks))


def text(p,arm="B"):
    lines = [f"# stage-v2 1 {int(arm=='B')}",f"P {p.serial} {int(p.complete)} {len(p.marks)}"]
    lines += ["E "+" ".join(str(v) for v in vars(e).values()) for e in p.eyes]
    lines += [f"M {k} {t:.6f}" for k,t in p.marks]
    return ("\n".join(lines)+"\n# dropped 0\n").encode("ascii")


def fixture(arm, admission=False):
    jobs, rows, table = [],[],{}
    for i in range(601):
        t = 2000.+50*i
        serial = i+1
        for eye,offset in ((2,0),(1,23),(0,36)):
            issue = t+offset
            begin = issue+103.
            sampled = eye==2 and serial%4==0
            if sampled:
                table[serial] = sample(arm,serial,begin+.1)
            j = dict(eye=eye,id=serial,issued=issue,finished=issue+1,seen=issue+20,start=begin,
                     end=begin+(10 if eye==2 else 2),shift=100.,kind=2 if eye==2 else 0,
                     stageSample=int(sampled),stageMarks=table[serial].ordinary() if sampled else 0,
                     twice=0,duplicates=0,hudN=int(not eye),hudProgram=int(not eye))
            if admission:
                j.update(dict.fromkeys(stage.QA,0))
                if not eye:
                    j.update(qaRun=1,qaAtUs=int(issue*1000),qaFlags=1)
            jobs.append(j)
        rows.append(dict(s=i*.05,submit=t+31,projected=1,geometry=1,failed=0,adTick=serial,
                         adBegan=t-1,adIssued=t+2,adCompleted=t+19,scene=serial,pair=serial))
    return rows,jobs,table


def verified():
    return dict(timing=dict(calibrated=True,focusVerified=True,pauses=0,blankSeconds=0,
                overBudget=False,posePct=90,split=0,workload=[[250,100,2000] for _ in range(25)]))


class StageChecks(unittest.TestCase):
    def test_window_study_is_bounded_and_unscorable(self):
        from tempfile import TemporaryDirectory
        from BenchReport import summarize
        import json
        args=dict(views=["frame:90:60"],strict=True)
        for repeat, count in ((False,2),(True,4)):
            p=plan.design(1043,"windowstudy",**args,repeat=repeat)
            plan.validate(p)
            self.assertEqual((64+count*36)*plan.MIB,p["maxBytes"])
            for i in range(1,count+1):
                m={s[:-3] for s in p["markers"] if s.endswith(f"-{i:02}")}
                self.assertTrue({"windowstudy","scale60","copytime","actors","fixedpx"}<=m)
                self.assertFalse({"lightmarks","stagetime","admittrace","hudproof"}&m)
            with TemporaryDirectory() as tmp:
                root=Path(tmp)
                meta=root/"Run.json"
                meta.write_text(json.dumps(dict(trial=p)),encoding="ascii")
                with self.assertRaisesRegex(ValueError,"cannot be scored"):
                    summarize(root)
                meta.write_text("{}",encoding="ascii")
                (root/"shapes-01.tsv").touch()
                with self.assertRaisesRegex(ValueError,"cannot be scored"):
                    summarize(root,stages=True)
            p["markers"].remove("windowstudy-01")
            with self.assertRaises(ValueError):
                plan.validate(p)
        for override in (dict(views=["frame:90:100"]),dict(strict=False),dict(glance=True),
                         dict(orbit=True),dict(reverse=True),dict(player=True)):
            with self.assertRaises(ValueError):
                plan.design(1043,"windowstudy",**{**args,**override})

    def test_stagetime_tables_and_zero_byte_markers_share_prefix(self):
        from tempfile import TemporaryDirectory
        p=plan.design(1043,"lightmarks",views=["frame:90:100"],strict=True,glance=True,repeat=True)
        with TemporaryDirectory() as tmp:
            root=Path(tmp)
            for marker in p["markers"]:
                (root/marker).touch()
            for n in range(1,5):
                (root/f"stagetime-{n:02}.tsv").write_text("record",encoding="ascii")
            stage.controls(root,p)
            for stray in ("stagetime-02","stagetime-99.tsv","stagetime-03.bak","lightmarks-01.tsv",
                          "ondemand-01","stale"):
                extra=root/stray
                extra.touch()
                with self.assertRaises(ValueError):
                    stage.controls(root,p)
                extra.unlink()
            (root/"stagetime-01").write_text("stale")
            with self.assertRaises(ValueError):
                stage.controls(root,p)
            (root/"stagetime-01").unlink()
            with self.assertRaises(ValueError):
                stage.controls(root,p)

    def test_diagnostic_plan_and_marker_balance(self):
        for name,limit in plan.STAGE_TESTS.items():
            for scale in (60,100):
                for reverse in (False,True):
                    p = plan.design(17,name,views=[f"frame:90:{scale}"],repeat=True,
                                    strict=True,glance=True,reverse=reverse)
                    plan.validate(p)
                    self.assertEqual(p["stageSchema"],"stage-v2")
                    self.assertEqual(p["maxBytes"],164*plan.MIB)
                    self.assertEqual("".join(t["arm"] for t in p["takes"]),"BAAB" if reverse else "ABBA")
                    for i,t in enumerate(p["takes"],1):
                        def on(tag):
                            return f"{tag}-{i:02}" in p["markers"]
                        self.assertEqual(on("pace30"),bool(limit))
                        self.assertEqual(on("admittrace"),name=="lightmarksAdmission")
                        self.assertEqual(on("stagetime"),t["arm"]=="A")
                        self.assertEqual(on("lightmarks"),t["arm"]=="B")
            with self.assertRaises(ValueError):
                plan.design(17,name)
            with self.assertRaises(ValueError):
                plan.design(17,name,views=["frame:80:60"],repeat=True,strict=True,glance=True)
            with self.assertRaises(ValueError):
                compare([],name)
            with self.assertRaises(ValueError):
                decide([dict(model=plan.MODEL,variant=name)])
        self.assertNotIn("stageSchema",plan.design(17))
        self.assertEqual(plan.design(17)["maxBytes"],112*plan.MIB)
        p["markers"].pop()
        with self.assertRaises(ValueError):
            plan.validate(p)

    def test_no_generic_admission_score(self):
        with patch("BenchScore.read_jobs",return_value=[dict(qaRun=0)]):
            with self.assertRaisesRegex(ValueError,"Admission"):
                measure(Path("pace-01.tsv"),[],{})

    def test_ties_preserve_submission_order(self):
        for arm in "AB":
            p = sample(arm,ties=True)
            read = stage.parse_stage(text(p,arm),1,arm)[5]
            self.assertEqual([k for k,_ in p.marks],[k for k,_ in read.marks])
            spans = self.fold(read,arm)
            self.assertEqual(len([k for _,k,_,_ in spans if k=="13.light"]),2)
            self.assertEqual(len([k for _,k,_,_ in spans if k=="13.residual"]),2 if arm=="B" else 0)
            self.assertAlmostEqual(sum(b-a for _,k,a,b in spans if k.split(".")[-1] in stage.PARENT
                                       or k in ("head","tail")),12.)

    @staticmethod
    def fold(p,arm="B",extent="3036x3036"):
        return stage.intervals(p,dict(id=p.serial,eye=2,stageSample=1,stageMarks=p.ordinary(),
                                     start=99.,end=111.),arm,extent)

    def test_reused_half_and_fallback(self):
        reused = sample(flags=set(FULL)-{"newHalf"})
        self.assertNotIn(101,[k for k,_ in reused.marks])
        self.assertIn("13.setupThroughLead",[k for _,k,_,_ in self.fold(reused)])
        p = sample(flags=["lit"])
        self.assertIn("16.glass",[k for _,k,_,_ in self.fold(p)])
        self.assertNotIn("14.background",[k for _,k,_,_ in self.fold(p)])
        self.assertNotIn("13.residual",[k for _,k,_,_ in self.fold(p)])

    def test_malformed_count_identity_or_clock(self):
        p = sample()
        b = text(p)
        for bad in [b+b, b.replace(b"dropped 0",b"dropped 2"), b.replace(b"stage-v2",b"stage-v1"),
                    b.replace(b"P 5 1 ",b"P 5 1 73"),b.replace(b"E 1 ",b"E 0 "),b[:-1],
                    b.replace(b"M 100 100.",b"M 100 500."),b"x"*(stage.MIB+1)]:
            with self.assertRaises(ValueError):
                stage.parse_stage(bad,1,"B")
        for take,arm in ((1,"A"),(2,"B")):
            with self.assertRaises(ValueError):
                stage.parse_stage(b,take,arm)
        for wrong in (replace(p,complete=False),replace(p,marks=tuple(x for x in p.marks if x[0]!=102)),
                      replace(p,marks=p.marks[:-1]),sample(start=120)):
            with self.assertRaises(ValueError):
                self.fold(wrong)
        with self.assertRaises(ValueError):
            self.fold(p,extent="1821x1821")

    def test_union_and_minimum_clear(self):
        u = stage.Union([(1,3),(2,4),(6,8)])
        self.assertEqual(u.overlap(2,7),3)
        self.assertEqual(u.overlap(4,6),0)
        clean = [(1,0,0,0)]*11
        for extra in ((0,0,0,0),(1,0,0,.1),(1,.1,0,0)):
            self.assertIsNone(stage.summarize_intervals(clean+[extra])["paddedMedianMs"])
        self.assertEqual(stage.summarize_intervals(clean+[(1,0,0,0)])["paddedMedianMs"],1)
        biased=stage.summarize_intervals(clean+[(5,1,1,1)]*12)
        self.assertEqual(biased["conditionalMedianSpanMs"],[0,5])

    def test_all_three_streams_and_missing_interior_case(self):
        rows,jobs,table = fixture("B",True)

        def run():
            return stage.observe(rows,jobs,table,1,"B","3036x3036",True)
        t = run()
        self.assertEqual(t["sampled"],t["seenOnDisplay"])
        self.assertEqual(t["children"],t["sampled"]*8)
        self.assertEqual(t["draws"]["refPositiveEyes"],t["sampled"]*2)
        self.assertEqual(t["nested"]["13.residual"]["paddedClear"],t["sampled"]*2)
        jobs[-1]["qaRun"]=3
        with self.assertRaisesRegex(ValueError,"admission"):
            run()
        jobs[-1]["qaRun"]=1
        jobs[-1]["shift"]=0
        with self.assertRaisesRegex(ValueError,"calibration"):
            run()
        jobs[-1]["shift"]=100.
        table.pop(220)
        with self.assertRaisesRegex(ValueError,"Missing interior"):
            run()

    def test_diagnostic_only_and_observer_disagreement(self):
        samples = {a:stage.observe(*fixture(a),1,a,"3036x3036") for a in "AB"}
        takes = [deepcopy(samples[a]) for a in "ABBA"]
        guards = [verified() for _ in takes]
        result = stage.contrast(takes,guards)
        self.assertIsNone(result["performanceVerdict"])
        self.assertEqual(result["observer"],"WITHIN SCREEN")
        self.assertIn("13.residual",result["paddedCoverageBothB"])
        takes[1]["observerMs"]["lightPair"]+=.2
        self.assertEqual(stage.contrast(takes,guards)["observer"],"HOLD")
        guards[2]["timing"]["focusVerified"]=False
        guards[2]["timing"]["workload"][5:12]=[None]*7
        flags = stage.contrast(takes,guards)["flags"]
        self.assertIn("workload",flags)
        self.assertIn("focus, clock or continuity",flags)


if __name__=="__main__":
    unittest.main()
