"""Strict, minimal, version-independent scoring for a committed player trial."""
from pathlib import Path
import re
from statistics import fmean, median
from BenchLab import load_json, plain
from BenchPlan import validate, START, END
from MotionTiming import percentile, read
from SessionEvidence import RIGS, starts, source_sizes


def measure(rows, take, plan, start=START, end=END):
    rows=[r for r in rows if start<=r["s"]<end]
    w,h=map(int,take["extent"].split("x"))
    if len(rows)<2 or rows[0]["s"]>start+.15 or rows[-1]["s"]<end-.15:
        raise ValueError("Incomplete display interval")
    expected=dict(projected=1,stage=0,geometry=1,thread=1,failed=0,
                  hz=take["hz"],w=w,h=h,profile=RIGS[take["rig"]][0],
                  glance=int(plan.get("glance",False)))
    deferred=0
    for row in rows:
        if any(row.get(k)!=v for k,v in expected.items()):
            raise ValueError("Wrong display or interrupted True VR worker")
        if (row["scene"]<=0 or row["pair"]<=0 or row["sceneAge"]<0 or
                row["fresh"] not in (0,1) or row["focused"] not in (0,1) or
                row["ease"] not in (0,1,2) or row["deferred"]<deferred or
                (row["deferred"] and not plan["strict"])):
            raise ValueError("Invalid presentation")
        deferred=row["deferred"]
    span=rows[-1]["submit"]-rows[0]["submit"]
    if not .95*(end-start)*1000<=span<=1.05*(end-start)*1000:
        raise ValueError("Submission clock disagrees with simulation clock")
    changes=[]
    pairs=missed=back=0
    for a,b in zip(rows,rows[1:]):
        dt=b["predict"]-a["predict"]
        slots=dt*take["hz"]*.001
        # Prediction includes wake-up jitter. Count only a gap larger than
        # half an extra period, as for the full instrumentation host.
        if (b["submit"]<=a["submit"] or dt<=0 or b["s"]<=a["s"] or b["pair"]<a["pair"]):
            raise ValueError("Broken display timeline")
        missed+=max(0,int(slots-.5))
        pairs+=int(b["fresh"])
        if b["scene"]!=a["scene"]:
            if not b["fresh"]:
                raise ValueError("Changed scene without a fresh pair")
            changes.append(b["submit"])
            back+=b["scene"]<a["scene"]
    if len(changes)<2:
        raise ValueError("No measurable scene transitions")
    if abs(median(b["predict"]-a["predict"] for a,b in zip(rows,rows[1:]))*take["hz"]-1000)>100:
        raise ValueError("Recorded clock does not agree with the selected display")
    # Include the two truncated endpoint holds in the long-stall count,
    # not the percentile. They can only understate the worst delay.
    gaps=[b-a for a,b in zip(changes,changes[1:])]
    holds=[changes[0]-rows[0]["submit"],*gaps,rows[-1]["submit"]-changes[-1]]
    return dict(displayHz=1000*(len(rows)-1)/span, scenesHz=1000*len(changes)/span,
                pairsHz=1000*pairs/span, age50=median(r["sceneAge"] for r in rows),
                age95=percentile([r["sceneAge"] for r in rows],.95),gap95=percentile(gaps,.95),
                longest=max(holds), hold100=sum(x>=100 for x in holds), missing=missed,
                turns=percentile([r["turnDeg"] for r in rows],.95),
                slowPct=100*fmean(r["ease"]>0 for r in rows),
                maxPressurePct=100*fmean(r["ease"]==2 for r in rows),
                focusLoss=sum(1-r["focused"] for r in rows),back=back)


def score(directory):
    run=load_json(plain(directory/"Run.json"))
    plan=run["trial"]
    validate(plan)
    if not plan.get("player") or run.get("playerProbe")!=1:
        raise ValueError("Not a player measurement")
    restore=load_json(plain(directory/"restored.json"))
    if not restore["graphicsUnchanged"] or not restore.get("desktopUnchanged",True) or restore["player"]!=run["installedSha256"]:
        raise ValueError("Incomplete restoration")
    data=plain(directory/"ThisSession.log").read_bytes()
    count=len(plan["takes"])
    stops=re.findall(rb"VR capture stopped\.[^\n]*?errors (\d+), captures (\d+), failed (\d+)\.",data)
    if (b"[ERROR]" in data or len(starts(data,plan["requestedMap"]))!=count or len(stops)!=count or
            any(int(e) or not int(n) or int(f) for e,n,f in stops)):
        raise ValueError("Failed session or missing capture")
    sizes=source_sizes(data,plan["requestedMap"],count)
    if None in sizes or len(set(sizes))!=1:
        raise ValueError("Missing or changed desktop source resolution")
    result=[]
    segments=(("still",4,9),("60d/s",9,15),("120d/s",15,21),("200d/s",21,27)) if plan.get("glance") else (
        ("still",4,9),("circle",9,19),("turn",19,27))
    for i,t in enumerate(plan["takes"]):
        rows=read(plain(directory/f"pace-{i+1:02}.tsv"))
        label=f"{t['rig']}:{t['hz']}:{t['scale']}"
        phases={tag:measure(rows,t,plan,a,b) for tag,a,b in segments}
        result.append(dict(view=label,source=sizes[i],phases=phases,**measure(rows,t,plan)))
    return dict(id=run["id"],revision=run["revision"],probe=run["worktreeHash"],env=run["environment"],
                trial=plan,results=result)


def show(dirs):
    runs=[score(Path(d)) for d in dirs]
    first=runs[0]
    for run in runs:
        if run["results"][0]["source"]!=first["results"][0]["source"]:
            raise ValueError("Different desktop source resolutions")
        if run["env"]!=first["env"] or run["probe"]!=first["probe"] or any(
                run["trial"].get(k)!=first["trial"].get(k) for k in ("requestedMap","glance","strict","orbit")):
            raise ValueError("Different environment, comparison harness, destination or motion")
    print("Fresh scenes and stereo pairs are counted separately from display submissions.")
    print("Desktop",first["results"][0]["source"],"one-slot" if first["trial"]["strict"] else "ordinary")
    phases=" ".join(f"{tag:>6}" for tag in first["results"][0]["phases"])
    print("Trial    revision  eye         Hz    worlds   pairs   p95gap  worst 100ms+  age95  missed   slow%  high% "+phases)
    for run in runs:
        for t in run["results"]:
            rates=" ".join(f"{m['scenesHz']:6.2f}" for m in t["phases"].values())
            status="  REJECT focus/order" if t["focusLoss"] or t["back"] else ""
            print(f"{run['id']:<9}{run['revision'][:8]}  {t['view']:<13}{t['displayHz']:5.1f} "
                  f"{t['scenesHz']:7.2f} {t['pairsHz']:7.2f} {t['gap95']:7.1f} {t['longest']:6.1f} "
                  f"{t['hold100']:5} {t['age95']:6.1f} {t['missing']:7} {t['slowPct']:7.1f} "
                  f"{t['maxPressurePct']:6.1f} {rates}{status}")
    return runs
