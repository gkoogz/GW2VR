"""Measurement for a single guarded True VR worker take, without retaining images."""
from collections import Counter
import hashlib
import math
from statistics import fmean, median

from BenchPlan import START, END
from CopyTiming import read as read_jobs
from MotionTiming import percentile, report
from QueueTiming import metrics
from SceneDelivery import SOURCE
from PoseArrivalTiming import observed


def center_stats(rows):
    """Count delivered game packets independently of scene swaps and XR submissions.
    A packet offered to both eyes does not prove every pixel used that packet.
    """
    if not any(k in rows[0] for k in ("tdMode","tdEyes","tdAge")):
        return {}
    mode=rows[0].get("tdMode")
    if mode not in (0,1) or any(r.get("tdMode")!=mode or r.get("tdEyes") not in (0,3)
            or not 0<=r.get("tdAge",-1)<60000 or (not r["tdEyes"] and r["tdAge"])
            or (r["tdEyes"] and (not mode or r["source"]<=0)) for r in rows):
        raise ValueError("Incoherent stereo center trace")
    live=[r for r in rows if r["tdEyes"]==3]
    changes=sum(a["source"]!=b["source"] for a,b in zip(live,live[1:]))
    span=rows[-1]["submit"]-rows[0]["submit"]
    if span<=0:
        raise ValueError("Invalid center timing interval")
    return dict(trueDepth=bool(mode),centerPct=100*len(live)/len(rows),
                centerHz=1000*changes/span,
                centerAge50=median(r["tdAge"] for r in live) if live else None,
                centerAge95=percentile([r["tdAge"] for r in live],.95) if live else None)


def trace_quality(rows):
    if not rows:
        raise ValueError("No rows for quality checks")
    if "srOwnLoad" not in rows[0] and "srTraceUs" not in rows[0]:
        return dict(focusVerified=None,unfocused=None,traceUs95=None)
    if any(r.get("srOwnLoad") not in (0,1) or not r.get("srTraceUs",-1)>=0 for r in rows):
        raise ValueError("Invalid scheduling evidence")
    lost=sum(r["srOwnLoad"]==0 for r in rows)
    return dict(focusVerified=not lost,unfocused=lost,
                traceUs95=round(percentile([r["srTraceUs"] for r in rows],.95),2))


def motion_windows(rows):
    """Separate deliberate turns, rest and recovery; measure rather than infer head velocity."""
    glance = bool(rows[0].get("srGlance"))
    windows = [("still",4,9,0)]
    if glance:
        windows += [("glance60",9,15,60), ("glance120",15,21,120), ("glance200",21,27,200)]
    else:
        windows += [("circle",9,19,None), ("sweep",19,27,None)]
    windows.append(("settle",27,29,0))
    result = {}
    for name,start,end,speed in windows:
        v = [r for r in rows if start<=r["s"]<end]
        if len(v)<2 or v[0]["s"]>start+.1 or v[-1]["s"]<end-.1:
            raise ValueError(f"Missing head samples for {name}")
        pairs = list(zip(v,v[1:]))
        stamp = [b["submit"] for a,b in pairs if b["scene"]!=a["scene"]]
        pans = [abs(math.degrees(math.remainder(b["panTarget"]-b["panShown"],math.tau))) for b in v]
        peak = None
        if "srHeadYaw" in v[0]:
            peak=max(abs(math.degrees(b["srHeadYaw"]-a["srHeadYaw"]))/(b["s"]-a["s"])
                     for a,b in pairs if b["s"]>a["s"])
        if glance and (peak is None or abs(peak-speed)>1.5):
            raise ValueError(f"Missed the requested head velocity in {name}")
        result[name]=dict(frames=len(v), peakYawDegPerSec=round(peak,1) if peak is not None else None,
            scenesHz=round(1000*len(stamp)/(v[-1]["submit"]-v[0]["submit"]),3),
            sceneAge95=round(percentile([r["sceneAge"] for r in v],.95),2),
            headDelta95=round(percentile([r["turnDeg"] for r in v],.95),2),
            panDistance95=round(percentile(pans,.95),3),
            edgeFramePct=round(100*fmean(r["outside"]>0 for r in v),3),
            interiorFramePct=round(100*fmean(r["interior"]>0 for r in v),3),
            outsidePct=round(100*fmean(r["outside"] for r in v)/2048,4),
            insidePct=round(100*fmean(r["interior"] for r in v)/1568,4),
            slowPct=round(100*fmean(r["ease"]==2 for r in v),2))
    return result


def display_jobs(rows, jobs):
    """Each submitted warp must own exactly one display issue in its CPU interval.

    The display timestamp ends before the compositor. Defer a GPU verdict if
    an adapter has no valid clock calibration. Never infer a missing offset.
    """
    display = sorted((x for x in jobs if x["eye"] == 1 and
                      rows[0]["submit"] < x["issued"] <= rows[-1]["submit"]),
                     key=lambda x: x["issued"])
    if len(display) != len(rows)-1:
        raise ValueError("Display ledger does not cover the scoring interval")
    errors, gaps, send = [], [], []
    prev = None
    calibrated = True
    for a, b, job in zip(rows, rows[1:], display):
        if (not a["submit"] < job["issued"] <= job["finished"] <= b["submit"]+.002 or
                (prev is not None and job["id"] != prev + 1)):
            raise ValueError("Ambiguous or discontinuous display timestamps")
        prev = job["id"]
        try:
            metrics(job)
        except ValueError:
            calibrated = False
        errors.append(job["end"]-job["shift"]-b["predict"])
        gaps.append(job["start"]-job["shift"]-job["handed"])
        send.append(job["handed"]-job["issued"])
    return dict(calibrated=calibrated, displayIssue50=median(send),
                gpuLatePct=100*fmean(x > 0 for x in errors) if calibrated else None,
                gpuSlack05=-percentile(errors,.95) if calibrated else None,
                gpuWait50=median(gaps) if calibrated else None,
                gpuWait95=percentile(gaps,.95) if calibrated else None)


def desktop_limit(rows, jobs):
    # The guarded source-rate experiment is active only between seconds
    # 6 and 27. Read actual source issuance well inside that window and
    # on both ends. Use the CPU clock, never the delayed GPU stamps.
    def markers(a,b):
        window=[r["submit"] for r in rows if a<=r["s"]<b]
        if not window:
            raise ValueError("Missing desktop limit interval")
        return {j["limit"] for j in jobs
                if j["eye"]==0 and window[0]<j["issued"]<window[-1]}
    middle=markers(7,26)
    if len(middle)!=1 or markers(4,5.5)!={0} or markers(27.5,29)!={0}:
        raise ValueError("Interrupted desktop experiment or missing control")
    return middle.pop()


def measure(path, data, info, *, admission=False):
    if any(r.get("hpEnable",0)!=0 or r.get("hpIssued",0)!=0 for r in data):
        raise ValueError("A correctness probe cannot be used for timing")
    jobs_path = path.with_name(path.name.replace("pace-", "copytime-"))
    jobs = read_jobs(jobs_path)
    if not jobs or ("qaRun" in jobs[0])!=admission:
        raise ValueError("Admission probes require their own diagnostic plan")
    rows = [r for r in data if START <= r["s"] < END]
    standard = report(data, START, END, pan=True, coverage=True)
    if (standard[0] != "worker" or standard[4] or rows[0]["s"] > START+.1 or
            rows[-1]["s"] < END-.1):
        raise ValueError("Need a complete, continuously projected True VR worker trial")
    if any(r["sdScene"] != r["scene"] or r["scene"] <= 0 or r["ease"] not in (0,1,2)
           for r in rows):
        raise ValueError("Missing scene identity or pressure level")
    hz = info["requestedHz"]
    period = 1000/hz
    span = rows[-1]["submit"] - rows[0]["submit"]
    rate = 1000/span
    missed = freezes = 0
    changes, fresh, steps, gaps = [], [], [], []
    pressure = Counter()
    skipped = 0
    for a, b in zip(rows, rows[1:]):
        dt = b["predict"] - a["predict"]
        if dt <= 0 or b["s"] < a["s"] or b["scene"] < a["scene"] or b["source"] < a["source"]:
            raise ValueError("Reversed display or scene clock")
        # Keep a stall in the result even when HeadPace resets its history.
        if b["submit"]-a["submit"] > 500 or dt > 500:
            freezes += 1
        elif dt > 1.5*period:
            missed += min(20,int(dt/period-.5))
        pressure[int(a["ease"])] += dt
        steps.append(b["submit"]-a["submit"])
        if b["fresh"]:
            fresh.append(b)
        if a["scene"] == b["scene"]:
            if b["sdBegan"] != a["sdBegan"]:
                raise ValueError("A held scene changed its start time")
            continue
        stamps = [b[k] for k in SOURCE]
        if (not b["fresh"] or not 0 < stamps[0] <= stamps[-1] <= b["submit"]+.002 or
                any(x > y+.002 for x,y in zip(stamps, stamps[1:]))):
            raise ValueError("Unordered scene receipt or a new scene on an old pair")
        skipped += int(b["scene"]-a["scene"]-1)
        if changes:
            gaps.append(b["submit"]-changes[-1]["submit"])
        changes.append(b)
    if not gaps:
        raise ValueError("No complete scene intervals")
    # Count held time in nominal display periods, even when the host itself missed a slot.
    first = [r["submit"]-r["sdBegan"] for r in changes]
    workload = []
    for sec in range(START, END):
        bucket = [r for r in changes if sec <= r["s"] < sec+1]
        workload.append([round(fmean(r[k] for r in bucket), 3) for k in ("calls","eligible","tileBytes")]
                        if bucket else None)
    denom = sum(pressure.values())
    source = sum(x["eye"]==0 and rows[0]["submit"] < x["issued"] <= rows[-1]["submit"] for x in jobs)
    if not source:
        raise ValueError("No game timestamps")
    uncovered = 100*sum(r["outside"] for r in rows)/(len(rows)*2048)
    poses=observed(rows) if any(r.get("adPose",0)>0 for r in rows) else {}
    inner = 100*sum(r["interior"] for r in rows)/(len(rows)*1568)
    result = dict(
        **center_stats(rows),
        start=START, end=END, jobsSha256=hashlib.sha256(jobs_path.read_bytes()).hexdigest(),
        displayHz=rate*len(steps), gameHz=rate*source, pairsHz=rate*len(fresh),
        desktopLimit=desktop_limit(rows,jobs),
        deferredStarts=rows[-1].get("srDelayed",0)-rows[0].get("srDelayed",0),
        poseClock=poses,
        hudTrial=rows[-1].get("hbUsed",0)-rows[0].get("hbUsed",0),
        hudFallback=rows[-1].get("hbFallback",0)-rows[0].get("hbFallback",0),
        hudBlank=all(r.get("hbEnable",0)==1 for r in rows),
        hudOff=all(r.get("hbEnable",0)==0 for r in rows),
        scenesHz=rate*len(changes), redrawHz=rate*(len(fresh)-len(changes)),
        sceneAge50=median(r["sceneAge"] for r in rows),
        predictedFirst50=median(r["predict"]-r["sdBegan"] for r in changes),
        pauses=freezes, blankSeconds=workload.count(None),
        first50=median(first), first90=percentile(first,.9), first95=percentile(first,.95),
        interval99=percentile(steps,.99), hold99=percentile(gaps,.99),
        holds8=sum(x >= 7.5*period for x in gaps), missed=missed,
        missedPct=100*missed/(missed+len(steps)),
        pressurePct=[round(100*pressure[i]/denom, 2) for i in range(3)],
        slowPct=100*pressure[2]/denom,
        readyQueue50=median(r["sdPicked"]-r["sdPublished"] for r in changes),
        builtQueue50=median(r["sdJoined"]-r["sdBuilt"] for r in changes),
        posePct=100*fmean(bool(r["pose"]) for r in fresh), split=sum(r["adPlayerSplit"]>0 for r in fresh),
        actors=fmean(r["adRendered"] for r in fresh), skips=skipped, pan95=float(standard[16]),
        outsidePct=uncovered, insidePct=inner, draws=fmean(r["calls"] for r in changes),
        workload=workload, motion=motion_windows(rows), **trace_quality(rows), **display_jobs(rows, jobs))
    return {key: round(val,4) if isinstance(val,float) else val for key,val in result.items()}
