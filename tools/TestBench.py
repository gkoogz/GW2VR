"""Finite lab, recovery, provenance and regression checks without GW2 or GPU."""
from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from BenchLab import MAX_DATA, MIN_FREE, capacity, exclusive, sha, write_json
from BenchPlan import design, validate, View, MODEL, START, END
from BenchReport import compare, decide
from BenchRun import Trial, checked_id, progress, request
from BenchScore import center_stats, desktop_limit, display_jobs, motion_windows, trace_quality


class TrueDepthDelivery(unittest.TestCase):
    def test_one_visual_check_without_timing_arms(self):
        for orbit in (True,False):
            p=design(350,"tdcheck",strict=True,glance=True,orbit=orbit)
            validate(p)
            self.assertEqual([c["arm"] for c in p["takes"]],["V"])
            self.assertEqual([60],p["scalePercent"])
            self.assertIn("tdpixels-01",p["markers"])
            self.assertIn("truedepth-01",p["markers"])
            self.assertEqual(p["maxBytes"],196*1024**2)
        for bad in (dict(repeat=True),dict(reverse=True),dict(strict=False),dict(glance=False),
                    dict(views=["frame:90:100"]),dict(player=True)):
            with self.assertRaises(ValueError):
                design(350,"tdcheck",**{**dict(strict=True,glance=True),**bad})

    def test_both_eyes_and_distinct_packets(self):
        fixed=design(350,"truedepth",repeat=True)
        validate(fixed)
        self.assertNotIn("orbit",fixed["markers"])
        self.assertIn("truedepth-02",fixed["markers"])
        plan=design(350,"truedepth",orbit=True,repeat=True)
        validate(plan)
        self.assertIn("tdcompare",plan["markers"])
        self.assertEqual([m for m in plan["markers"] if m.startswith("truedepth-")],
                         ["truedepth-02","truedepth-03"])
        rows=[dict(tdMode=1,tdEyes=e,tdAge=a,submit=25*i,source=n)
              for i,(n,e,a) in enumerate([(1,3,10),(1,0,0),(1,3,60),(2,3,5),(3,3,10)])]
        values=center_stats(rows)
        self.assertEqual((values["centerPct"],values["centerHz"],values["centerAge50"]),(80,20,10))
        self.assertEqual(center_stats([{}]),{})
        visual=design(350,"tdinspect",orbit=True,repeat=True,glance=True,strict=True)
        validate(visual)
        self.assertEqual("ABBAV","".join(x["arm"] for x in visual["takes"]))
        self.assertEqual(["tdpixels-05"],[m for m in visual["markers"] if m.startswith("tdpixels-")])
        self.assertEqual(visual["maxBytes"]-plan["maxBytes"],132*1024*1024)
        with self.assertRaises(ValueError):
            design(350,"tdinspect",orbit=True,views=["frame:90:100"],glance=True,strict=True)
        for bad in [dict(tdEyes=1),dict(tdEyes=2),dict(tdAge=-1),dict(tdMode=0),dict(source=0)]:
            with self.assertRaises(ValueError):
                center_stats([dict(rows[0],**bad),*rows[1:]])


class WindowReader(unittest.TestCase):
    def test_sequence_and_pending(self):
        from BenchWindows import summarize
        raw=("1 101 ok 30 4 12 42 1 D10,10,200,90\n2 412 ok 30 5 0 30 1 D10,10,200,90\n"
             "3 705 invalid 0 0 0 0 0\n4 1104 limit 130 129 0 130 0\n"
             "5 1365 empty 0 0 5 5 0\n6 1630 refused 0 0 0 0 0\n")
        tail="samples=6 pending=1 version=3"
        report=summarize(raw+tail,details=True)
        self.assertIn("1..2 (2) at 101..412 max-step-ms=311 ok",report)
        self.assertIn("ok=2 refused=1 limit=1 invalid=1 empty=1 unresolved=0 other-target-draws=17",report)
        self.assertIn("peak-transforms=129 max-step-ms=399",report)
        self.assertIn("4 1104 limit 130 129",report)
        for bad in ("",raw,raw+tail+"0",raw+tail.replace("6","5"),raw.replace("2 412","3 412")+tail,
                    raw.replace("2 412","2 100")+tail,raw.replace("2 412","2 101")+tail,
                    raw.replace(" D10,10,200,90","")+tail,raw.replace("D10","T10")+tail,
                    raw.replace("1 D10","0 D10")+tail,raw.replace("limit 130","ok 130")+tail,
                    raw.replace("12 42","12 39")+tail,raw.replace("0 5 5","3 5 5")+tail):
            with self.assertRaises(ValueError):
                summarize(bad)

    def test_empty_and_clock_wrap(self):
        from BenchWindows import summarize
        report=summarize("1 4294967196 empty 0 0 0 0 0\n2 160 empty 0 0 0 0 0\nsamples=2 pending=0 version=2")
        self.assertIn("No accepted geometry",report)
        self.assertIn("max-step-ms=260",report)

    def test_arm_is_not_a_closed_take(self):
        from BenchWindows import tables
        for variant,state in (("same","finished"),("windowstudy","finishing")):
            with patch("BenchWindows.diagnostic",return_value=({"trial":{"takes":[1],"variant":variant}},b"",{})),\
                    patch("BenchWindows.progress",return_value=(state,1)):
                with self.assertRaises(ValueError):
                    list(tables(None))


class HudParity(unittest.TestCase):
    def test_original_host(self):
        from BenchEvidence import identities
        p=design(1043,"hudproof",views=["frame:90:60"],strict=True,glance=True)
        m=dict(trial=p,id="test",requestedMap=1043,scalePercent=[60],markers=p["markers"],
               revision="1"*40,worktreeHash="2"*64,simSha256="3"*64,installedSha256="4"*64,
               buildConfigSha256="5"*64,previousLogSha256="0"*64,
               files={"GW2VR.dll":"4"*64,"settings.ini":"6"*64},
               environment=dict(settingsSha256="6"*64,graphicsSha256="7"*64,
                                proxySha256="8"*64,gameBuild=1,adapters=["card"]))
        r=dict(player="4"*64,preferences=[],graphicsUnchanged=True,desktopUnchanged=True,
               adaptersAfter=["card"])
        identities(m,deepcopy(m),r,"test")
        for name,change in [("installed",dict(simSha256=m["installedSha256"])),
                            ("no_hash",dict(buildConfigSha256="")),("scale",dict(scalePercent=[100])),
                            ("worktree",dict(worktreeHash="a")),("map",dict(requestedMap=1)),
                            ("player",dict(playerProbe=True)),("host",dict(revision="0"*39))]:
            with self.subTest(name=name),self.assertRaises(ValueError):
                bad=dict(m,**change)
                identities(bad,deepcopy(bad),r,"test")
        for change in (dict(adaptersAfter=["other"]),dict(preferences=["settings.ini"]),
                       dict(graphicsUnchanged=1),dict(player="9"*64)):
            with self.assertRaises(ValueError):
                identities(m,deepcopy(m),dict(r,**change),"test")
        with self.assertRaises(ValueError):
            identities(m,dict(m,simSha256="9"*64),r,"test")

    def test_untimed_plan(self):
        plan=design(1043,"hudproof",views=["frame:90:60"],strict=True,glance=True)
        validate(plan)
        self.assertEqual(["V"],[t["arm"] for t in plan["takes"]])
        self.assertEqual(["hudproof-01"],[m for m in plan["markers"] if m.startswith("hud")])
        self.assertEqual(88*1024*1024,plan["maxBytes"])
        for args in (dict(repeat=True),dict(reverse=True),dict(suite="scale"),dict(player=True)):
            with self.assertRaises(ValueError):
                design(1043,"hudproof",**args)
        plan["markers"].append("hudblank-01")
        with self.assertRaises(ValueError):
            validate(plan)

    def test_live_hud_proof(self):
        from BenchHudProof import totals, shape, COUNTERS
        import BenchScore
        plan=design(1043,"hudproof",strict=True,glance=True)
        raw=dict(w=1821,h=1821,hpEnable=1,hbEnable=0,hbUsed=0,hbFallback=0,
                 srFenceClock=1,srGlance=1,srRig=0,srOwnLoad=1,scene=1,requestedHz=90,
                 thread=1,geometry=1,projected=1,failed=0,stage=0)
        raw.update({"hp"+k:0 for k in COUNTERS})
        rows=[]
        ink,cells,blocks=shape(2560,1440)
        self.assertEqual((ink,cells,blocks),(11714560,460800,230400))
        for i in range(301):
            n=min(128,max(0,(i-100)*5))
            rows.append(dict(raw,s=i/10,hpIssued=n,hpDone=n,hpWidth=2560 if n else 0,
                             hpHeight=1440 if n else 0,hpHistory=max(0,n-1),hpActive=2*n,
                             hpCellsSeen=n*cells,hpInkSeen=ink*n,hpProofSeen=n*(blocks+4),
                             hpWitness=(n+31)//32,hpSkipped=blocks//2*((n+31)//32),
                             hpInkNonzero=14*n,hpWindows=n))
        result=totals(rows,plan)
        self.assertEqual(result["compared"],128)
        self.assertNotIn("Windows",result["unobservedFlags"])
        self.assertIn("WindowCells",result["unobservedContent"])
        with self.assertRaisesRegex(ValueError,"correctness"):
            BenchScore.measure(None,rows,None)
        for key,value in dict(hpIssued=129,hpFailed=2,hpWidth=2559,hpHistory=121,
                              hpInkBad=1,hpCellBad=1,hpProofBad=1,hbEnable=1,hpEnable=0,
                              hpWitness=3,hpSkipped=0,hpActive=0,hpInkNonzero=0,
                              hpContradictions=1,srOwnLoad=0,projected=0,hpInkSeen=1).items():
            with self.subTest(key=key),self.assertRaises(ValueError):
                bad=list(rows)
                bad[187]=dict(rows[187],**{key:value})
                totals(bad,plan)


def sample(**extra):
    return dict(dict(scenesHz=24., pairsHz=26., gameHz=60., displayHz=89., first50=110.,
                     first95=130., hold99=70., calibrated=True, missedPct=1., gpuLatePct=3.,
                     posePct=99., split=0, pan95=.4, insidePct=.1, outsidePct=.3, skips=0,
                     focusVerified=True, workload=[[300,185,500000] for _ in range(END-START)]), **extra)


class PlanTests(unittest.TestCase):
    def test_desktop_experiment_proof(self):
        plan=design(1043,"desktop30",repeat=True,strict=True)
        self.assertEqual([m for m in plan["markers"] if m.startswith("pace")],
                         ["pace30-02","pace30-03"])
        rows=[dict(s=i/10,submit=i*100.) for i in range(40,290)]
        jobs=[dict(eye=0,issued=i*100.+3,limit=30 if 60<=i<270 else 0) for i in range(40,290)]
        self.assertEqual(desktop_limit(rows,jobs),30)
        jobs[0]["limit"]=30
        with self.assertRaises(ValueError):
            desktop_limit(rows,jobs)
        jobs[0]["limit"]=jobs[90]["limit"]=0
        with self.assertRaises(ValueError):
            desktop_limit(rows,jobs)

    def test_player_uses_no_experiment_matrix(self):
        plan=design(1,player=True,glance=True,views=["frame:90:100"])
        validate(plan)
        self.assertEqual(set(plan["markers"]),
                         {"worker","glance-01","glance-02","ninety-01","ninety-02","scale100-01","scale100-02"})
        with self.assertRaises(ValueError):
            design(1,"slots",player=True)

    def test_strict_balanced(self):
        trial=design(1043,"both","range",strict=True)
        validate(trial)
        self.assertEqual("".join(t["arm"] for t in trial["takes"]),"ABBAAB")
        self.assertEqual({t["extent"] for t in trial["takes"]},{"1832x1920","2160x2400","3036x3036"})
        self.assertEqual(trial["scalePercent"],[100]*6)
        self.assertNotIn("displayrate-01",trial["markers"])
        self.assertNotIn("displayrate-03",trial["markers"])
        self.assertIn("displayrate-05",trial["markers"])
        for i,t in enumerate(trial["takes"],1):
            self.assertIn(f"fenceclock-{i:02}",trial["markers"])
            self.assertEqual(f"singlelead-{i:02}" in trial["markers"],t["arm"]=="B")
        self.assertEqual(View.parse("tall:144:75").extent(),"1620x1800")
        self.assertEqual([t["arm"] for t in design(1,reverse=True,repeat=True)["takes"]],list("BAAB"))

    def test_glances_require_recorded_starts_stops_and_peaks(self):
        plan=design(1,"one",glance=True,repeat=True)
        validate(plan)
        self.assertEqual(sum(k.startswith("glance-") for k in plan["markers"]),4)
        rows=[dict(s=t/100,srHeadYaw=0,srGlance=1,submit=t*10,scene=t//5,
                   sceneAge=40,panTarget=0,panShown=0,turnDeg=0,ease=0,
                   outside=1,interior=0) for t in range(400,2900)]
        with self.assertRaises(ValueError):
            motion_windows(rows)
        import math
        for k,speed in enumerate((60,120,200)):
            rows[520+k*600]["srHeadYaw"]=math.radians(speed)/100
        data=motion_windows(rows)
        self.assertEqual(data["glance200"]["peakYawDegPerSec"],200.)
        self.assertEqual(data["settle"]["peakYawDegPerSec"],0.)

    def test_refuse_unbounded_or_unreviewed_conditions(self):
        for kwargs in ({"views":["frame:90:200"]},{"views":["frame:80:61"]},
                       {"views":["compact:80:60"]*2},{"suite":"range","repeat":True},
                       {"variant":"depth"},{"views":["../gpu:80:60"]},{"views":["tall:85:55"]}):
            with self.assertRaises(ValueError):
                design(1,**kwargs)
        m=design(1)
        m["markers"].append("depth-01")
        with self.assertRaises(ValueError):
            validate(m)
        for x in ("../escape","lab/foo",r"lab\x","Con","tmp","aux","build","con","z:bad","x.","lab-1/.."):
            with self.assertRaises(ValueError):
                checked_id(x)

    def test_space_is_shared(self):
        capacity(1,MIN_FREE+100,100)
        for n,f,b in ((MAX_DATA-99,MIN_FREE+200,100),(1,MIN_FREE+99,100),(0,MIN_FREE,-1)):
            with self.assertRaises(ValueError):
                capacity(n,f,b)


class ReportTests(unittest.TestCase):
    def test_missing_focus_is_not_a_verified_win(self):
        for focus in (None,False):
            pairs=[(sample(),sample(scenesHz=29.,focusVerified=focus),order) for order in ("AB","BA")]
            self.assertEqual(compare(pairs,"one")["decision"],"INCONCLUSIVE")
        quality=trace_quality([{"srOwnLoad":1,"srTraceUs":200.},{"srOwnLoad":0,"srTraceUs":220.}])
        self.assertFalse(quality["focusVerified"])
        self.assertEqual(quality["unfocused"],1)
        self.assertEqual(quality["traceUs95"],219.)
        with self.assertRaises(ValueError):
            trace_quality([{"srOwnLoad":2,"srTraceUs":2.}])

    def test_no_credit_for_same_build_or_one_way_trial(self):
        p=[(sample(),sample(scenesHz=25.),"AB")]
        self.assertEqual(compare(p,"same")["decision"],"UNBALANCED")
        self.assertEqual(compare(p,"one")["decision"],"REVERSE")
        p.append((sample(),sample(scenesHz=25.),"BA"))
        self.assertEqual(compare(p,"one")["decision"],"REVIEW")
        p[1]=(sample(scenesHz=21.),sample(scenesHz=23.),"BA")
        self.assertEqual(compare(p,"one")["decision"],"NO CLEAR GAIN")

    def test_stall_and_small_persistent_backoff_do_not_pass(self):
        for condition in (dict(pauses=1),dict(blankSeconds=1),dict(missedPct=.9),dict(first50=122.),
                          dict(overBudget=True),dict(slowPct=16.)):
            pairs=[(sample(missedPct=.06,slowPct=0),sample(**dict(dict(scenesHz=27.,missedPct=.06),**condition)),order)
                   for order in ("AB","BA")]
            self.assertEqual(compare(pairs,"one")["decision"],"HOLD",condition)
        pairs=[(sample(pairsHz=33.),sample(pairsHz=27.,scenesHz=26.),order) for order in ("AB","BA")]
        self.assertEqual(compare(pairs,"one")["decision"],"REVIEW")

    def test_no_credit_for_worse_tracking_or_unlike_load(self):
        for key,val in (("gpuLatePct",8.),("gameHz",45.),("split",1),("missedPct",4.),
                        ("pan95",1.),("posePct",86.),("outsidePct",.7)):
            pairs=[(sample(),sample(scenesHz=33.,**{key:val}),order) for order in ("BA","AB")]
            self.assertEqual(compare(pairs,"one")["decision"],"HOLD",key)
        for item in (sample(workload=[[260,185,500000]]*(END-START)),sample(calibrated=False,gpuLatePct=None)):
            self.assertEqual(compare([(sample(),item,"AB")],"one")["decision"],"INCONCLUSIVE")

    def test_matching_requires_two_distinct_inputs(self):
        run=dict(model=MODEL,variant="same",map=375,binary="abc",orbit=True,
                 environment={"adapter":"gpu"},window=[4,29],takes=[
                    dict(arm=arm,rig="frame",eyeSize="1821x1821",scalePercent=60,requestedHz=90,
                         sourceAtStart="2560x1440",fenceClock=False,rendering="worker",
                         sha256=arm,timing=sample()) for arm in ("A","B")])
        self.assertEqual(decide([run])[0]["scatterHz"],0)
        self.assertEqual(decide([dict(run,graphicsUnchanged=False)])[0]["decision"],"INCONCLUSIVE")
        for other in (run,dict(run,model="legacy"),dict(run,environment={}),dict(run,map=701)):
            with self.assertRaises(ValueError):
                decide([run,other])
        with self.assertRaises(ValueError):
            decide([run,dict(run,glance=True)])
        mixed=deepcopy(run)
        mixed["takes"][0]["requestedHz"]=80
        with self.assertRaises(ValueError):
            decide([mixed])

    def test_deadline_needs_a_complete_calibrated_ledger(self):
        rows=[dict(submit=i*10.,predict=i*10.+8) for i in (1,2,3)]
        jobs=[dict(eye=1,id=i,issued=i*10.+1,handed=i*10.+2,finished=i*10.+3,
                   start=i*10.+12,end=i*10.+15,seen=i*10.+8,shift=9.) for i in (1,2)]
        self.assertEqual(display_jobs(rows,jobs)["gpuWait50"],1.)
        self.assertEqual(display_jobs(rows,jobs)["gpuLatePct"],0)
        self.assertIsNone(display_jobs(rows,[dict(r,shift=0) for r in jobs])["gpuLatePct"])
        with self.assertRaises(ValueError):
            display_jobs(rows,jobs[:1])
        with self.assertRaises(ValueError):
            display_jobs(rows,[jobs[0],dict(jobs[1],id=4)])


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        tmp=TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        d=Path(tmp.name).resolve()
        self.lab=SimpleNamespace(root=d,lab=d/"lab",audit=d/"frame-audit",dll=d/"timing.dll",
                                 storage=lambda maximum:dict(reserved=maximum))
        self.lab.checked_host=lambda:dict(simSha256=sha(self.lab.dll))
        game=d/"game"
        addon=game/"addons"/"GW2VR"
        recovery=d/"rollback"
        for path in (self.lab.lab,self.lab.audit,addon,recovery):
            path.mkdir(parents=True)
        for p in (game/"Gw2-64.exe",game/"dxgi.dll",addon/"GW2VR.dll",addon/"GW2VR.log",
                  addon/"settings.ini",d/"graphics.xml",self.lab.dll):
            p.write_text(p.name)
        self.dll=addon/"GW2VR.dll"
        self.settings=addon/"settings.ini"
        write_json(self.lab.lab/"bench.local.json",dict(addon=str(addon),rollback=str(recovery),
                   graphics=str(d/"graphics.xml"),playerSha256=sha(self.dll)))
        self.session=Trial(self.lab)
        self.closed=patch("BenchRun.stopped",return_value=True)
        self.running=self.closed.start()
        self.addCleanup(self.closed.stop)
        fake=patch("BenchRun.host_info",return_value=[])
        fake.start()
        self.addCleanup(fake.stop)

    def test_rollback_even_without_session_or_log(self):
        self.session.arm("sample",design(1))
        self.assertEqual(sha(self.dll),sha(self.lab.dll))
        self.settings.write_text("changed after launch")
        self.session.log.write_text("truncated")
        with self.assertRaises(ValueError):
            self.session.finish()
        self.assertEqual(self.dll.read_text(),"GW2VR.dll")
        self.assertEqual(self.settings.read_text(),"settings.ini")
        self.assertEqual((self.session.rollback/"sample"/"post-settings.ini").read_text(),"changed after launch")
        self.assertFalse(self.session.receipt.exists())
        self.assertFalse(any(self.lab.audit.iterdir()))

    def test_wrong_player_or_live_game_never_replaced(self):
        self.running.return_value=False
        with self.assertRaises(ValueError):
            self.session.arm("sample",design(1))
        self.running.return_value=True
        self.session.arm("sample",design(1))
        self.dll.write_text("foreign")
        with self.assertRaises(ValueError):
            self.session.finish(partial=True)
        self.assertEqual(self.dll.read_text(),"foreign")
        self.assertTrue(self.session.receipt.exists())

    def test_no_launch_over_existing_data(self):
        (self.lab.audit/"prior").touch()
        with self.assertRaises(ValueError):
            self.session.arm("sample",design(1))
        self.assertTrue((self.lab.audit/"prior").exists())
        self.assertEqual(self.dll.read_text(),"GW2VR.dll")

    def test_recovery_after_interrupted_copy_lost_settings_and_failed_report(self):
        self.session.arm("recover",design(1))
        self.assertIn("finish",self.session.notice.read_text())
        unknown=self.dll.with_name("GW2VR.dll.bench-swap")
        unknown.write_bytes(b"short")
        self.settings.unlink()
        (self.lab.audit/"Run.json.new").write_bytes(b"{")
        with patch("BenchRun.shutil.copyfileobj",side_effect=OSError("simulated interruption")):
            with self.assertRaises(OSError):
                self.session.finish(partial=True)
        self.assertTrue(self.session.receipt.exists())
        self.assertEqual(sha(self.dll),sha(self.lab.dll))
        self.session.finish(partial=True)
        self.assertFalse(self.session.notice.exists())
        self.assertEqual(self.dll.read_text(),"GW2VR.dll")
        self.assertEqual(self.settings.read_text(),"settings.ini")
        self.assertEqual(unknown.read_bytes(),b"short")

    def test_one_writer_and_explicit_game_exit(self):
        with exclusive(self.lab.root):
            with self.assertRaises(ValueError):
                with exclusive(self.lab.root):
                    self.fail("two writers")
        with exclusive(self.lab.root):
            self.running.return_value=False
            with self.assertRaises(ValueError):
                self.session.await_exit(0)
            self.running.return_value=True
            self.session.await_exit(0)

    def test_only_after_a_fresh_complete_take(self):
        self.session.arm("sample",design(1))
        stamp,_,_=self.session.read()
        folder=self.lab.audit
        self.assertEqual(progress(folder,stamp,b""),("waiting",1))
        with self.assertRaises(ValueError):
            request(folder)
        (folder/"run.once").rename(folder/"run-1.claimed")
        text=(b" Game phase world, own link 1, map 1, cursor 1.\n"
              b" Timing worker. Take 1, map 1, target 1, current 1.\n")
        self.assertEqual(progress(folder,stamp,text),("measuring",1))
        text+=b" VR capture stopped. Shaders 3, errors 0, captures 33, failed 0.\n"
        self.assertEqual(progress(folder,stamp,text),("finishing",1))
        (folder/"pace-01.tsv").write_text("data")
        self.assertEqual(progress(folder,stamp,text),("finishing",1))
        simple=dict(stamp,playerProbe=1,trial=design(1,player=True))
        self.assertEqual(progress(folder,simple,text),("next",1))
        (folder/"copytime-01.tsv").write_text("data")
        self.assertEqual(progress(folder,stamp,text),("next",1))
        study=dict(stamp,trial=dict(stamp["trial"],variant="windowstudy"))
        retired=b" Window study retired. Take 1. XR joined, game bindings released.\n"
        self.assertEqual(progress(folder,study,text+retired),("finishing",1))
        (folder/"shapes-01.tsv").write_text("data")
        self.assertEqual(progress(folder,study,text),("finishing",1))
        self.assertEqual(progress(folder,study,text+retired),("next",1))
        for wrong in (retired+retired,retired.replace(b"Take 1.",b"Take 2.")):
            with self.assertRaises(ValueError):
                progress(folder,study,text+wrong)
        for bad in (text.replace(b"errors 0",b"errors 1"),text.replace(b"map 1,",b"map 2,")):
            with self.assertRaises(ValueError):
                progress(folder,stamp,bad)
        self.session.finish(partial=True)


if __name__ == "__main__":
    unittest.main()
