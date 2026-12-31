"""Small invented receipts only. No checkout changes, lab, GPU, game or network."""
import hashlib
import json
import math
from pathlib import Path
import tempfile
import unittest

import contrast as C

B = C.readers()
PLAN = B.BenchPlan.design(1043, "blank", views=["frame:90:100"], repeat=True, strict=True, glance=True)


def put(path, obj):
    path.write_text(json.dumps(obj, allow_nan=False), encoding="utf-8")


def fixture(path, n, tags=True):
    # Twenty toy submissions/s. The deliberately sparse 90 Hz predictions
    # exercise lost-slot accounting. All GPU lanes have different origins.
    trial = n in (2, 3)
    pace, jobs = [], []
    fields = C.JOB_FIELDS + (C.EXTRA if tags else [])
    every = 3 if trial else 4
    for i in range(70, 601):
        sec = i/20
        t = n*100000 + i*50
        scene, phase = divmod(i, every)
        yaw = sum(max(0, min(sec-a, 6))*v for a, v in ((9, 60), (15, 120), (21, 200)))
        row = dict(s=sec, submit=t, predict=t+2, projected=1, stage=0, geometry=1, thread=1,
            scene=scene, source=i, pair=scene, pairAge=2, sceneAge=20, fresh=int(not phase),
            failed=0, w=3036, h=3036, requestedHz=90, panTarget=.003*i, panShown=.003*i,
            panNative=.003*i, panGate=0, outside=0, interior=0, turnDeg=1, pose=1, ease=2,
            sdScene=scene, calls=1500, eligible=1000, tileBytes=60000, adTick=scene,
            adRendered=8, adPlayerSplit=0, colEnabled=1, colRequested=i, colIssued=i,
            inSettleMs=500, marginMs=0, fitBuild=0, srOpen=i, srOffered=i, srStarts=i,
            srSurplus=1, srPhase=1, srRig=0, srSustained=1, srDisplay=1, srDemand=0,
            srSingleLead=0, srSlotBudget=0, srFenceClock=1, srGlance=1, srOwnLoad=1,
            srHeadYaw=math.radians(yaw), srTraceUs=1, workerWidth=3036, fixedPixels=1,
            halfPixels=0, newOnly=0, captureOnly=0, freePair=0, quietWait=0, sfExperiment=6,
            sfCross=0, hbEnable=int(trial), hbUsed=i if trial else 0, hbFallback=0, hpEnable=0)
        row.update(dict.fromkeys(B.SceneDelivery.SOURCE, t-35-phase*50))
        pace.append(row)
        for eye, when, ms in ((0, t-40, 3.5 if trial else 4), (1, t-3, .5), (2, t-20, 5.75 if trial else 7)):
            if eye == 2 and phase:
                continue
            shift = (500, -1000, 2200)[eye]
            job = dict.fromkeys(fields, 0)
            job.update(eye=eye, id=scene if eye == 2 else i, issued=when-1, handed=when-.75,
                       finished=when-.5, start=when+shift, end=when+shift+ms, shift=shift,
                       seen=when+ms+1, kind=2 if eye == 2 else 0)
            if tags and not eye:
                job.update(hudN=1, hudProgram=1+int(trial), hudW=2560, hudH=1440,
                           hudSceneW=2560, hudSceneH=1440, hudFlags=197, hudHistory=1, hudLayout=9)
            if tags and eye == 2 and scene % 4 == 0:
                job.update(stageSample=1, stageMarks=16)
            jobs.append(job)
    for prefix, items in (("pace", pace), ("copytime", jobs)):
        lines = [" ".join(items[0])] + [" ".join(map(str, r.values())) for r in items]
        if prefix == "copytime":
            lines.append("# dropped 0")
        (path/f"{prefix}-{n:02}.tsv").write_text("\n".join(lines)+"\n", encoding="ascii")


def archive(path, tags=True):
    storage = dict(bytes=12000, retained=4, free={k: 200<<30 for k in ("C:", "D:", "F:")})
    env = dict(adapters=[{"Name": "toy"}], gameBuild=1, proxySha256="c"*64,
               settingsSha256="d"*64, graphicsSha256="e"*64)
    meta = dict(id=path.name, trial=PLAN, markers=PLAN["markers"], requestedMap=1043,
                scalePercent=PLAN["scalePercent"], simSha256="1"*64, installedSha256="2"*64,
                revision="3"*40, worktreeHash="4"*64, buildConfigSha256="5"*64,
                environment=env, files={"GW2VR.dll": "2"*64, "settings.ini": "d"*64},
                previousLogBytes=0, previousLogSha256=hashlib.sha256(b"").hexdigest(),
                before=dict(storage, reserve=PLAN["maxBytes"]))
    for key in ("Run", "closed"):
        put(path/(key+".json"), meta)
    put(path/"restored.json", dict(player="2"*64, after=dict(storage, reserve=0),
        desktopUnchanged=True, graphicsUnchanged=True, adaptersAfter=env["adapters"], preferences=[]))
    for key in PLAN["markers"]:
        (path/key).touch()
    (path/"target-map.txt").write_text("1043", encoding="ascii")
    (path/"display.tsv").write_text(
        "submitted retired peak waits totalMs maxMs\n2300 2300 1 0 0.0000 0.0000\n"*4,
        encoding="ascii")
    log = "Game phase world, avatar, own link 1, ready map 1043,\n"
    for n in range(1, 5):
        (path/f"run-{n}.claimed").write_text(str(n), encoding="ascii")
        log += (f"2026-12-30 00:0{n}:00.000 Timing worker. Take {n}, map 1043, target 1043, current 1.\n"
                "OpenXR stereo active at 3036 x 3036 per eye. Scale 100%, Recommended 3036 x 3036.\n"
                "Starting third-person capture on map 1043. source 2560 x 1440.\n"
                "Render state steady, selected True VR Fixed, paused 0. active 1, failed 0\n"
                "adapter local 1500 / budget 2000\n"
                "VR capture stopped. errors 0, captures 500, failed 0.\n")
        fixture(path, n, tags)
    for name in ("ThisSession.log", "GW2VR.log"):
        (path/name).write_text(log, encoding="ascii")
    return rescore(path)


def rescore(path):
    run = B.BenchReport.summarize(path)
    put(path/"score.json", dict(runs=[run], comparison=B.BenchReport.decide([run])))
    return run


def change(path, field, value, at=130):
    lines = path.read_text("ascii").splitlines()
    parts = lines[at].split()
    parts[lines[0].split().index(field)] = str(value)
    lines[at] = " ".join(parts)
    path.write_text("\n".join(lines)+"\n", encoding="ascii")


class ContrastTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix="contrast-mini-")
        cls.addClassCleanup(temp.cleanup)
        cls.folder = Path(temp.name)
        cls.run_record = archive(cls.folder)

    def read(self):
        return C.run(self.folder, B)

    def test_display(self):
        f=self.folder/"display.tsv"
        keep=f.read_bytes()
        try:
            for invalid in [keep[:-10],keep+keep,keep.replace(b"2300",b"2299",1),
                    keep.replace(b"1 0 ",b"2 0 "),keep.replace(b"0.0000",b"2.0000")]:
                f.write_bytes(invalid)
                self.assertEqual(self.read()["timingDecision"],"REFUSED")
        finally:
            f.write_bytes(keep)

    def test_balanced(self):
        result = self.read()
        self.assertEqual(result["timingDecision"], "REVIEW ONLY", result.get("reason"))
        self.assertEqual(result["gates"]["directSavedMs"], .5)
        self.assertEqual(result["gates"]["exactOutput"], "EXTERNAL RECEIPT REQUIRED")
        self.assertEqual(result["contrasts"][1]["worldSavedMs"], 1.25)
        self.assertEqual(result["contrasts"][1]["fromTake"], 4)
        self.assertEqual(result["repeats"][0]["delta"]["scenesHz"], 0)
        self.assertEqual(result["contrasts"][0]["load"]["matchedSeconds"], list(range(4, 29)))
        self.assertGreater(result["takes"][1]["stageSplit"]["sampled"]["n"], 0)
        self.assertGreater(result["takes"][1]["metrics"]["missedPct"], 0)
        self.assertNotIn(str(self.folder), json.dumps(result))

    def test_missing_and_stale(self):
        path = self.folder
        marker = path/"hudproof-03"
        try:
            marker.touch()
            self.assertIn("marker", self.read()["reason"])
        finally:
            marker.unlink()
        for name in ("closed.json", "restored.json", "ThisSession.log", "score.json"):
            f = path/name
            old = f.read_bytes()
            try:
                if name == "closed.json":
                    f.unlink()
                elif name == "restored.json":
                    put(f, dict(C.document(f), preferences=["settings.ini"]))
                elif name == "ThisSession.log":
                    f.write_bytes(old.replace(b"current 1", b"current 0"))
                    (path/"GW2VR.log").write_bytes(f.read_bytes())
                else:
                    put(f, dict(runs=[], comparison=[]))
                self.assertEqual(self.read()["timingDecision"], "REFUSED", name)
            finally:
                f.write_bytes(old)
                if name == "ThisSession.log":
                    (path/"GW2VR.log").write_bytes(old)

    def test_contamination_or_clock(self):
        for prefix, key, val in (("pace", "hpEnable", 1), ("pace", "hbFallback", 1),
                                 ("pace", "srOwnLoad", 0), ("copytime", "shift", 0),
                                 ("copytime", "hudProgram", 3), ("copytime", "id", 20)):
            f = self.folder/f"{prefix}-02.tsv"
            old = f.read_bytes()
            try:
                change(f, key, val)
                if key not in ("hbFallback", "id"):
                    rescore(self.folder)
                self.assertEqual(self.read()["timingDecision"], "REFUSED", key)
            finally:
                f.write_bytes(old)
                rescore(self.folder)

    def test_calibrated_overlap(self):
        # Move the display interval into every game GPU interval in take 02.
        # Their unadjusted card stamps remain 1,500 ms apart.
        f = self.folder/"copytime-02.tsv"
        old = f.read_bytes()
        try:
            lines = f.read_text("ascii").splitlines()
            keys = lines[0].split()
            for i, line in enumerate(lines):
                if line.startswith("1 "):
                    row = dict(zip(keys, line.split()))
                    for k in ("issued", "handed", "finished", "start", "end", "seen"):
                        row[k] = str(float(row[k])-35)
                    lines[i] = " ".join(row.values())
            f.write_text("\n".join(lines)+"\n", encoding="ascii")
            rescore(self.folder)
            outcome = self.read()
            self.assertEqual(outcome["takes"][1]["noKnownOverlap"]["n"], 0)
            self.assertIsNone(outcome["gates"]["directSavedMs"])
            self.assertEqual(outcome["timingDecision"], "INCONCLUSIVE")
        finally:
            f.write_bytes(old)
            rescore(self.folder)

    def test_thresholds(self):
        def verdict(rates=(10, 11, 11, 10), saving=.35, span=1, support=25,
                    late=False, exposure=25, workload=25, latency=0, budget=False):
            ts = [dict(r["timing"], scenesHz=rate) for rate, r in zip(rates, self.run_record["takes"])]
            ts[1]["overBudget"] = budget
            for t in ts[1:3]:
                t["first50"] -= latency
            ts[2]["workload"] = [([3000, 1000, 60000] if i >= workload else row)
                                 for i, row in enumerate(ts[2]["workload"])]
            pairs = [(ts[0], ts[1], "AB"), (ts[3], ts[2], "BA")]
            standard = B.BenchReport.compare(pairs, "blank")
            groups = [{(s,): [(4-saving*(arm == "B"), True)] for s in range(4, 4+support)}
                      for arm in "ABBA"]
            detail = [dict(arm=arm, world=dict(meanMs=7-(span if i == 2 else 1)*(arm == "B")),
                           exactShares=dict(gpuLatePct=.001 if late and i == 1 else 0, missedPct=0),
                           tagged=True, stageSplit={"sampled": {"n": 12}, "unsampled": {"n": 38}},
                           usedSeconds=exposure) for i, arm in enumerate("ABBA")]
            return C.evaluate(ts, detail, groups, standard, B)

        self.assertEqual(verdict(support=20)["timingDecision"], "REVIEW ONLY")
        self.assertEqual(verdict(support=19)["timingDecision"], "INCONCLUSIVE")
        self.assertEqual(verdict(exposure=1)["timingDecision"], "INCONCLUSIVE")
        self.assertEqual(verdict(workload=19)["timingDecision"], "INCONCLUSIVE")
        self.assertEqual(verdict(saving=.3499)["timingDecision"], "NO CLEAR GAIN")
        self.assertEqual(verdict(span=.9999)["timingDecision"], "NO CLEAR GAIN")
        self.assertEqual(verdict(budget=True)["timingDecision"], "HOLD")
        self.assertEqual(verdict(late=True)["timingDecision"], "HOLD")
        for rates in ((10, 10.3, 10.3, 10), (10, 11, 13, 12), (10, 10, 13, 10)):
            self.assertFalse(verdict(rates)["gates"]["sceneThroughput"])
        latency = verdict((10, 10, 10, 10), latency=5)
        self.assertEqual(latency["standard"]["decision"], "REVIEW")
        self.assertEqual(latency["timingDecision"], "NO CLEAR GAIN")

    def test_matched_class_counts(self):
        a = {(4, "full"): [(4, True)]*5, (5, "other"): [(7, False)]}
        b = {(4, "full"): [(3, True)], (5, "other"): [(6, True)], (5, "wrong"): [(100, True)]}
        result = C.direct(a, b, [4, 5], False)
        self.assertEqual((result["equivalentJobsPerArm"], result["savedMs"]), (2, 1))
        self.assertEqual(C.direct(a, b, [4, 5], True)["matchedSeconds"], 1)

    def test_legacy(self):
        with tempfile.TemporaryDirectory(prefix="contrast-old-", dir=self.folder.parent) as tmp:
            archive(Path(tmp), tags=False)
            out = C.run(tmp, B)
            self.assertEqual(out["timingDecision"], "INCONCLUSIVE", out.get("reason"))
            self.assertIsNone(out["gates"]["directSavedMs"])
            self.assertIsNone(out["takes"][0]["stageSplit"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
