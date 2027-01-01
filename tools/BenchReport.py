"""Compare complete same-setting pairs. Counters can veto, never certify, visual fidelity."""
from collections import defaultdict
from pathlib import Path
from statistics import fmean
import json
import re

from BenchPlan import START, END, MODEL, DESKTOP_TESTS, STAGE_TESTS, validate
from BenchScore import measure, center_stats
from SessionEvidence import verify


def relative(a,b):
    return abs(b-a) / max(1, abs(a), abs(b))


def comparable(a,b):
    """Keep all seconds and flag unbalanced work. A stall gets a separate veto."""
    if len(a) != END-START or len(a) != len(b):
        raise ValueError("Unequal load windows")
    complete = [(x,y) for x,y in zip(a,b) if x and y]
    if not complete:
        return 0, False
    left, right = zip(*complete)
    means = [relative(fmean(x),fmean(y)) for x,y in zip(zip(*left), zip(*right))]
    match = sum(all(relative(x,y) <= tol for x,y,tol in zip(xrow,yrow,(.08,.10,.15)))
                for xrow,yrow in complete)
    return match, (match >= .80*len(a) and all(x <= tol for x,tol in zip(means,(.05,.08,.10))))


def compare(pairs, variant):
    """Screen one configuration. Thresholds are engineering margins, not confidence intervals."""
    if variant in STAGE_TESTS:
        raise ValueError("Stage attribution has no timing comparison")
    if not pairs:
        raise ValueError("Nothing to compare")
    matched, reasons, uncertain, notes, impacts = [], set(), set(), set(), []
    balanced = {prior for _,_,prior in pairs} == {"AB", "BA"}
    aa = [a for a,_,_ in pairs]
    bb = [b for _,b,_ in pairs]
    for a,b,order in pairs:
        if order not in ("AB", "BA"):
            raise ValueError("Two opposite arms are required")
        n, ok = comparable(a["workload"], b["workload"])
        matched.append(n)
        if not ok:
            uncertain.add("workload")
        if not a["calibrated"] or not b["calibrated"]:
            uncertain.add("GPU clock unavailable")
        if any(x.get("focusVerified") is False for x in (a,b)):
            uncertain.add("foreground scheduling interrupted")
        if any(x.get("focusVerified") is None for x in (a,b)):
            notes.add("legacy trace without focus checks")
        if a.get("pauses",0) or a.get("blankSeconds",0):
            uncertain.add("control froze")
        if b.get("pauses",0) or b.get("blankSeconds",0):
            reasons.add("candidate froze")
        if b.get("overBudget"):
            reasons.add("adapter over budget")
        if a.get("overBudget"):
            uncertain.add("control over budget")
        if b["split"]>a["split"]:
            reasons.add("more split actor inputs")
        elif a["split"]:
            notes.add("existing split actor inputs")
        if min(a["posePct"], b["posePct"]) < 1:
            uncertain.add("no pose sample")
        if b["gameHz"] < .95*a["gameHz"]:
            notes.add("game rate fell")
            if b["gameHz"] < min(60., a["gameHz"])*.95:
                reasons.add("slower game supply")
        if b["pairsHz"] < .96*a["pairsHz"]:
            notes.add("fewer stereo pairs")
        if a.get("motion",{}).keys()!=b.get("motion",{}).keys():
            raise ValueError("Different motion workloads")
        impacts.append({k:round(b[k]-a[k],4) for k in ("scenesHz","first50","first95",
                       "displayHz","pairsHz","gameHz","missedPct","hold99")})
    def center(group, key):
        return fmean(row[key] for row in group)
    def difference(key):
        return center(bb,key) - center(aa,key)
    def spread(group, key):
        v = [r[key] for r in group]
        return max(v)-min(v)
    def scatter(key):
        return max(spread(aa,key),spread(bb,key))
    result = dict(pairs=impacts, matchedSeconds=matched, secondsPerPair=END-START,
                  reversed=balanced, spreadHz=[round(spread(g,"scenesHz"),3) for g in (aa,bb)],
                  gainHz=round(difference("scenesHz"),3), ageChangeMs=round(difference("first50"),2),
                  submitChangeHz=round(difference("displayHz"),2),lostChange=round(difference("missedPct"),2),
                  notes=sorted(notes))
    # Never reward an unreliable control. Differences larger than our
    # engineering margin but within the repeat spread require another test.
    for key, margin, reason in (
            ("scenesHz", -.03*center(aa,"scenesHz"), "scene rate"),
            ("displayHz", -.015*center(aa,"displayHz"), "display rate"),
            ("missedPct", min(1.,max(.35,.15*center(aa,"missedPct"))), "lost display slots"),
            ("gpuLatePct", 2., "late GPU submissions"),
            ("gpuSlack05", -1.5, "GPU slack"),
            ("gpuWait95", 2., "GPU queue tail"),
            ("slowPct", 12., "more time at full backoff"),
            ("first50", max(3., .05*center(aa,"first50")), "typical latency"),
            ("first95", max(5., .05*center(aa,"first95")), "tail latency"),
            ("hold99", max(5.,.10*center(aa,"hold99")), "long scene holds"),
            ("posePct",-2., "pose coverage"),
            ("pan95",.35, "camera error"),
            ("insidePct",.025, "inner coverage"),
            ("outsidePct",.10, "edge coverage"),
            ("skips",1, "skipped scenes")):
        if any(r.get(key) is None for r in aa+bb):
            continue
        severity = 1 if margin>0 else -1
        drops = [(b[key]-a[key])*severity for a,b,_ in pairs]
        delta = fmean(drops)
        if delta > abs(margin):
            if delta > scatter(key) and min(drops)>0:
                reasons.add(reason)
            else:
                uncertain.add(reason+" varies")
        elif max(drops)>2*abs(margin):
            uncertain.add(reason+" outlier")
    hz_floor = max(.03*center(aa,"scenesHz"), 2/(END-START), scatter("scenesHz"))
    # A good average must not hide a new coverage hole during a turn.
    for phase in aa[0].get("motion",{}):
        for metric,limit in (("insidePct",.12),("outsidePct",.35),("panDistance95",1.0)):
            diffs=[b["motion"][phase][metric]-a["motion"][phase][metric] for a,b,_ in pairs]
            if fmean(diffs)>limit and min(diffs)>0:
                reasons.add(phase+" "+metric)
            elif max(diffs)>2*limit:
                uncertain.add(phase+" "+metric+" varies")
    age_floor = max(.05*center(aa,"first50"), 3., scatter("first50"))
    up = min(d["scenesHz"] for d in impacts) > 0 and difference("scenesHz") > hz_floor
    faster = (max(d["first50"] for d in impacts) < 0 and
              difference("first50") < -age_floor and difference("scenesHz") >= -.01*center(aa,"scenesHz"))
    if variant == "same":
        if up or faster:
            uncertain.add("false gain on identical code")
        decision = "UNBALANCED" if reasons or uncertain else "REPEATABILITY"
        result.update(scatterHz=round(spread(aa+bb,"scenesHz"),3),
                      scatterMs=round(spread(aa+bb,"first50"),2))
    elif "candidate froze" in reasons or "adapter over budget" in reasons:
        decision = "HOLD"
    elif uncertain:
        decision = "INCONCLUSIVE"
    elif reasons:
        decision = "HOLD"
    elif not balanced:
        decision = "REVERSE"
    else:
        decision = "REVIEW" if up or faster else "NO CLEAR GAIN"
    if decision=="REVIEW" and "legacy trace without focus checks" in notes:
        decision="INCONCLUSIVE"
    if variant in DESKTOP_TESTS:
        decision="DIAGNOSTIC"
    if variant in ("truedepth","tdinspect"):
        result["notes"].append("Separate center and surround rates. Pixel agreement needs a visual check.")
        decision="SEPARATE STREAMS" if decision!="HOLD" else decision
    return dict(result, decision=decision, flags=sorted(reasons|uncertain),
                sceneFloorHz=round(hz_floor,3), ageFloorMs=round(age_floor,2))


def summarize(folder, *, stages=False):
    """Revalidate original bytes on every comparison. Legacy sets are descriptive only."""
    folder = Path(folder)
    meta = json.loads((folder/"Run.json").read_text(encoding="utf-8-sig"))
    plan = meta.get("trial")
    observed = (plan or {}).get("variant")=="desktop22"
    if observed:
        from BenchEvidence import diagnostic
        from BenchOrbit import review
        diagnostic(folder)
        if {p.name for p in folder.glob("orbitclock-*.tsv")} != {f"orbitclock-{i:02}.tsv" for i in range(1,5)}:
            raise ValueError("Incomplete orbit timing set")
    elif any(folder.glob("orbitclock-*.tsv")):
        raise ValueError("Unplanned orbit timings")
    if (plan or {}).get("variant")=="windowstudy" or any(folder.glob("shapes-*.tsv")):
        raise ValueError("A window shape study cannot be scored for performance")
    if ((plan or {}).get("variant") in STAGE_TESTS) != stages:
        raise ValueError("Stage observations require their own reader")
    if not stages and any(folder.glob("stagetime-*.tsv")):
        raise ValueError("Unplanned stage observations cannot be scored")
    unchanged = True
    if plan is not None:
        validate(plan)
        if plan["variant"]=="hudproof":
            raise ValueError("HUD proof has no timing score")
        restored = json.loads((folder/"restored.json").read_text(encoding="utf-8-sig"))
        if restored.get("player") != meta["installedSha256"]:
            raise ValueError("Unverified player restore")
        if not restored.get("desktopUnchanged",True):
            raise ValueError("Desktop resolution, refresh or graphics driver changed or could not be verified")
        unchanged = restored.get("graphicsUnchanged") is True
        if any(meta[k] != plan[k] for k in ("markers", "requestedMap", "scalePercent")):
            raise ValueError("Receipt and plan differ")
        if len(list(folder.glob("*.claimed"))) != len(plan["takes"]) or (folder/"run.once").exists():
            raise ValueError("Incomplete request history")
    admission = stages and plan["variant"]=="lightmarksAdmission"
    analyzer = measure
    pictures=plan and plan["variant"] in ("tdinspect","tdcheck")
    if not pictures and any(folder.glob("center-*.tdp")):
        raise ValueError("Unexpected center picture record")
    if pictures:
        def analyzer(path,rows,info):
            if path.name!=f"pace-{len(plan['takes']):02}.tsv":
                return measure(path,rows,info)
            return center_stats([r for r in rows if START<=r["s"]<END])
    if admission:
        from functools import partial
        analyzer = partial(measure, admission=True)
    data = verify(folder, analyze=analyzer)
    blocks = re.split(r" Timing (?:worker|direct|Depth)\.", (folder/"ThisSession.log")
                      .read_text(encoding="utf-8",errors="replace"))[1:]
    for i,(take,block) in enumerate(zip(data["takes"],blocks)):
        samples = re.findall(r"adapter local (\d+) / budget (\d+)",block)
        take["adapterMiB"] = max((int(x) for x,_ in samples),default=None)
        take["budgetMiB"] = min((int(y) for _,y in samples if int(y)),default=None)
        take["timing"]["overBudget"] = any(int(x)>int(y)>0 for x,y in samples)
        if not plan:
            continue
        case = plan["takes"][i]
        hybrid_name="True Depth" if plan["orbit"] else "True Depth Fixed"
        if pictures and case["arm"]=="V":
            if not take["timing"].get("trueDepth") or f"selected {hybrid_name}, paused 0." not in block:
                raise ValueError("Wrong mode on untimed visual check")
            continue
        expected_limit=DESKTOP_TESTS.get(plan["variant"],("",0))[1] if case["arm"]=="B" else 0
        if stages:
            expected_limit=STAGE_TESTS[plan["variant"]]
        if take["timing"]["desktopLimit"]!=expected_limit:
            raise ValueError("Desktop experiment does not match the trial")
        blanks=f"hudblank-{i+1:02}" in plan["markers"]
        timing=take["timing"]
        if (timing["hudBlank"]!=blanks or timing["hudOff"]==blanks or timing["hudFallback"] or
                (timing["hudTrial"]>0)!=blanks):
            raise ValueError("Unconfirmed HUD dispatch or fallback in the test interval")
        if (take.get("rig") != case["rig"] or take["eyeSize"] != case["extent"] or
                take["requestedHz"] != case["hz"] or take["scalePercent"] != case["scale"] or
                take["fenceClock"] != plan["strict"] or not take["sourceAtStart"]):
            raise ValueError("Runtime did not use the planned configuration")
        stops = re.findall(r"VR capture stopped\..*?errors (\d+), captures (\d+), failed (\d+)\.", block)
        if len(stops) != 1 or int(stops[0][0])+int(stops[0][2]) or not int(stops[0][1]):
            raise ValueError("Incomplete or failed capture")
        hybrid=plan["variant"] in ("truedepth","tdinspect") and case["arm"]=="B"
        mode=hybrid_name if hybrid else "True VR "+("Orbit" if plan["orbit"] else "Fixed")
        if not re.search(r"Render state \w+, selected "+mode+r", paused 0\..*?active 1, failed 0",block):
            raise ValueError("Missing confirmation of the requested stereo mode")
        if (plan["variant"] in ("truedepth","tdinspect") or "trueDepth" in timing) and timing.get("trueDepth")!=hybrid:
            raise ValueError("Unexpected center renderer selection")
        take["arm"], take["pair"] = case["arm"], case["pair"]
        if observed:
            take["orbitTiming"]=review(folder,i+1,take)
    if pictures:
        if len(data["takes"])!=len(plan["takes"]) or len(blocks)!=len(data["takes"]):
            raise ValueError("Missing distinct visual take")
        probe=data["takes"].pop()
        if plan["variant"]=="tdcheck":
            from BenchCenterProof import inspect
            data["ownership"]=inspect(folder,strict_owner=True)
        data["visualOnly"]=dict(file=probe["file"],sha256=probe["sha256"],
                                images=len(list(folder.glob("center-*.tdp"))))
    if observed:
        from BenchOrbit import gates
        data["orbitGates"]=gates(data["takes"])
    return dict(data, model=MODEL if plan else "legacy", window=[START,END],
                variant=plan["variant"] if plan else None, orbit=plan["orbit"] if plan else None,
                environment=meta.get("environment"),graphicsUnchanged=unchanged,
                glance=bool(plan and plan.get("glance")))


def decide(runs):
    if not runs:
        raise ValueError("No runs")
    if any(run["model"] != MODEL for run in runs):
        if len(runs) != 1:
            raise ValueError("Cannot pool unversioned measurements")
        return []
    if any(run["variant"] in STAGE_TESTS for run in runs):
        raise ValueError("Stage observations cannot be pooled for speed")
    variant = runs[0]["variant"]
    groups, hashes = defaultdict(list), set()
    for run in runs:
        if (not run.get("environment") or run.get("glance")!=runs[0].get("glance") or
                any(run[k]!=runs[0][k] for k in ("binary","model","variant","map","environment","orbit","window"))):
            raise ValueError("Control, host, environment or workload recipe changed")
        for r in run["takes"]:
            if r["sha256"] in hashes:
                raise ValueError("Duplicate measurements cannot serve as replication")
            hashes.add(r["sha256"])
        for left, right in zip(run["takes"][::2], run["takes"][1::2]):
            a, b = sorted((left,right),key=lambda r:r["arm"])
            keys = ("rig","eyeSize","requestedHz","scalePercent","sourceAtStart","fenceClock","rendering")
            if any(a[k]!=b[k] for k in keys):
                raise ValueError("Unlike settings within an A/B pair")
            groups[tuple(a[k] for k in keys)].append((a["timing"], b["timing"],left["arm"]+right["arm"]))
    results = [dict(group=list(key),**compare(pairs,variant)) for key,pairs in groups.items()]
    if any(not run.get("graphicsUnchanged",True) for run in runs):
        for result in results:
            result["decision"] = "INCONCLUSIVE"
            result["flags"].append("game graphics file changed")
    return results


def table(runs, *, motion=False):
    print(f"Seconds [{START}, {END}) per take. First and p95 are measured from capture to first submit in ms.")
    print(" # arm rig         eye     Hz  game   XR  pairs scenes first   p95 hold99  miss% GPUlate%  slow%   pan95   rays% split")
    for run in runs:
        print(f"{run['model']}  map {run['map']}  {run['binary'][:10]}  "
              f"{run['variant'] or 'descriptive only'}")
        for i,r in enumerate(run["takes"],1):
            v = r["timing"]
            late = f"{v['gpuLatePct']:.2f}" if v["calibrated"] else "unknown"
            print(f"{i:2}  {r.get('arm','-')}  {r.get('rig','-'):<7} {r['eyeSize']:>9} {r['requestedHz']:3} "
                  f"{v['gameHz']:5.1f} {v['displayHz']:5.1f} {v['pairsHz']:5.1f} {v['scenesHz']:5.1f} "
                  f"{v['first50']:5.1f} {v['first95']:5.1f} {v['hold99']:6.1f} {v['missedPct']:6.2f} "
                  f"{late:>8} {v['pressurePct'][2]:6.1f} {v['pan95']:7.2f} {v['outsidePct']:7.3f} {v['split']:4}")
            if v.get("trueDepth"):
                print(f"     center {v['centerHz']:.2f} Hz, both eyes supplied {v['centerPct']:.2f}%, "
                      f"packet age median/p95 {v['centerAge50']}/{v['centerAge95']} ms")
            if "orbitTiming" in r:
                o=r["orbitTiming"]
                b=o["steady"]
                print(f"     Interior submissions {b['submissionsHz']:.2f}/s, scenes {b['scenesHz']:.2f}/s, "
                      f"maximum observed hold {b['maxObservedHoldMs']:.1f} ms, "
                      f"jobs near 22 ms {o['cadence']['nearTargetPct']:.1f}%, {o['outcomes']}")
            if motion:
                if v["focusVerified"] is not None:
                    print(f"     scheduling interrupted for {v['unfocused']} samples, row formatting p95 {v['traceUs95']:.1f} us")
                print("     phase     yaw max   scenes  age95  delta95  pan95  edge rays%  inner rays%   slow%")
                for phase,m in v["motion"].items():
                    speed=m["peakYawDegPerSec"]
                    peak=f"{speed:.1f}" if speed is not None else "-"
                    print(f"     {phase:<10} {peak:>6}  {m['scenesHz']:6.1f}  {m['sceneAge95']:5.0f}  "
                          f"{m['headDelta95']:6.2f}  {m['panDistance95']:6.2f}  "
                          f"{m['outsidePct']:9.3f}   {m['insidePct']:9.3f}  {m['slowPct']:6.1f}")
        if "orbitGates" in run:
            g=run["orbitGates"]
            print(f"     8-26 s. Holds over 83 ms {g['holds']}. Cadence separated {g['observedCadence']}. Queue {g['holdGate']}.")
            for arm,t in g["timing"].items():
                print(f"     {arm} {t['clean']}/{t['attempts']} clean, {t['within23']} by 23 ms. "
                      f"Upper median {t['upperMedianClean']} ms, p90 {t['upperP90Clean']} ms. {t['observation']}")
            print("     "+g["conclusion"])
    for decision in decide(runs):
        rig,size,hz,percent,source,strict,_ = decision["group"]
        print(f"{rig} {size} {percent}% {hz}Hz on {source} {'one-slot' if strict else 'ordinary'} "
              f"{decision['decision']}  {decision['gainHz']:+.2f} scenes/s, "
              f"{decision['ageChangeMs']:+.1f} ms, {decision['submitChangeHz']:+.2f} submits/s, "
              f"{decision['lostChange']:+.2f} pp missed  load match {decision['matchedSeconds']}/{END-START} s "
              f"{', '.join(decision['flags']+decision['notes'])}")
        if "scatterHz" in decision:
            print(f"  A/A range {decision['scatterHz']:.2f} scenes/s and {decision['scatterMs']:.2f} ms")
    print("GPU late uses the simulator's predicted instant. REVIEW still requires image and headset checks.")
