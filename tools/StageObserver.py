"""Additional observer screen for one already closed stage-v2 run. Read only.

Use the local BenchStages.py reader. No launch,
capture, invocation of the bench driver or pooling across conditions.
"""
from bisect import bisect_right
from collections import Counter, defaultdict
import json
from pathlib import Path
from statistics import fmean

if __name__=="__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    args = parser.parse_args()

from BenchStages import (STAGE_MODEL, WINDOW, Union, copy, digest, metrics, motion,
                         num, phase, read_stage, require, score)


def path_key(pair):
    """The first member is the diagnostic exposure, the rest are common path facts."""
    path = []
    extra = 0
    for e in pair.eyes:
        split = e.has("split") and not e.has("carried")
        extra += int(e.has("carry")) + int(e.has("newHalf")) + 2*int(split)
        path.append((e.flags,e.w,e.h,e.hw,e.hh,e.ref,bool(e.refracted),e.late,bool(e.overlaid)))
    return extra,tuple(k for k,t in pair.marks if k<100),tuple(path)


def groups(workers, stamps, times, rows, arm, foreign):
    """Anchor on a sampled worker followed by exactly three gaps and another sample."""
    out = defaultdict(list)
    skipped = Counter()
    for i,job in enumerate(workers):
        if not job["stageSample"]:
            continue
        block = workers[i:i+5]
        if len(block)<5:
            skipped["end"]+=1
            continue
        require(all(a["id"]+1==b["id"] for a,b in zip(block,block[1:])), "Worker gap")
        if [j["stageSample"] for j in block] != [1,0,0,0,1]:
            skipped["cadence"]+=1
            continue
        interval = block[:4]
        labels = [phase(rows[bisect_right(times,j["start"]-j["shift"])-1]["s"]) for j in interval]
        if len(set(labels))!=1:
            skipped["turnBoundary"]+=1
            continue
        p = stamps[job["id"]]
        key = path_key(p)
        require(len(p.marks)-1-p.ordinary()==(key[0] if arm=="B" else 0), "Wrong child count")
        if not key[0]:
            skipped["noChildOpportunity"]+=1
            continue
        key += (labels[0],tuple(j["kind"] for j in interval))
        values = [metrics(j) for j in interval]
        lengths = [v["ms"] for v in values]
        issue = [v["issue"] for v in values]
        busy = [foreign.overlap(j["start"]-j["shift"],j["end"]-j["shift"]) for j in interval]
        elapsed = [j["issued"] for j in block]
        sample = {}
        for name, series in (("gpu",lengths), ("issue",issue), ("foreign",busy),
                             ("issuedStep",[b-a for a,b in zip(elapsed,elapsed[1:])])):
            rest = fmean(series[2:])
            sample.update({name+"0":series[0],name+"1":series[1],name+"23":rest,
                           name+"0minus23":series[0]-rest,name+"1minus23":series[1]-rest,
                           name+"All":fmean(series)})
        out[key].append(sample)
    return out,dict(skipped)


def balanced(groups):
    """Direct standardization across all four takes. No selective trimming or sorted pairing."""
    common = set.intersection(*(set(g) for g in groups))
    weights = {k:min(len(g[k]) for g in groups) for k in common}
    total = sum(weights.values())
    n = [sum(len(x) for x in g.values()) for g in groups]
    if not total:
        return dict(cycles=n,common=0,usable=False)
    fields = next(iter(groups[0].values()))[0].keys()
    means = []
    for g in groups:
        means.append({field:sum(weight*fmean(item[field] for item in g[k])
                                for k,weight in weights.items())/total for field in fields})
    return dict(cycles=n,common=total,usable=total>=24 and all(total>=.70*v for v in n),
                commonExposure={str(k):sum(w for a,w in weights.items() if a[0]==k)
                                for k in sorted({a[0] for a in weights})},means=means)


def differences(means,order):
    require(order in ("ABBA","BAAB") and len(means)==4,"Coverage needs the two opposite orders")
    output = {}
    for key in means[0]:
        a,b = [[m[key] for m,r in zip(means,order) if r==tag] for tag in "AB"]
        d = [v-u for v,u in zip(b,a)]
        noise = max(abs(a[1]-a[0]),abs(b[1]-b[0]))
        output[key] = dict(A=num(fmean(a)),B=num(fmean(b)),BA=[num(x) for x in d],
                           shift=num(fmean(d)),repeatSpread=num(noise),
                           absoluteShiftPlusSpread=num(abs(fmean(d))+noise),
                           maxObservedPositive=num(max(0,*d)),
                           sameDirectionBeyondSpread=(min(d)>0 or max(d)<0) and abs(fmean(d))>noise)
    return output


def analyze(directory):
    directory = Path(directory)
    result = score(directory)
    require(result["schema"]==STAGE_MODEL=="stage-v2" and result["window"]==list(WINDOW)==[8,26]
            and result["performanceVerdict"] is None,"Unsupported timing diagnostic")
    allgroups, excluded, order, cover = [],[],"",[]
    for take in result["takes"]:
        i,arm = take["take"],take["arm"]
        order += arm
        paths = {k:directory/f"{k}-{i:02}.tsv" for k in ("pace","copytime","stagetime")}
        stamps = read_stage(paths["stagetime"],i,arm)
        rows = [r for r in motion(paths["pace"]) if WINDOW[0]<=r["s"]<WINDOW[1]]
        times = [r["submit"] for r in rows]
        jobs = copy(paths["copytime"])
        workers = sorted((j for j in jobs if j["eye"]==2 and
                          times[0]<=j["start"]-j["shift"] and j["end"]-j["shift"]<=times[-1]),
                         key=lambda j:j["issued"])
        foreign = Union((j["start"]-j["shift"],j["end"]-j["shift"]) for j in jobs if j["eye"]!=2)
        require(len(workers)==take["workers"] and
                all(digest(v)==take["inputSha256"][k] for k,v in paths.items()), "Changed observer input")
        g,lost = groups(workers,stamps,times,rows,arm,foreign)
        require(take["sampled"]==sum(lost.values())+sum(map(len,g.values())), "Missing cycle")
        allgroups.append(g)
        excluded.append(lost)
        cover.append(take["sampled"])
    common = balanced(allgroups)
    means = common.pop("means",None)
    if means:
        common["matchedMs"] = differences(means,order)
    common["coverage"] = common.pop("usable") and all(common["common"]>=.70*n for n in cover)
    common["parentScreenClear"] = result["observer"]=="WITHIN SCREEN"
    return dict(schema="observer-1",identity=result["identity"],order=order,sampled=cover,
                excluded=excluded,observer=result["observer"],flags=result["flags"],**common,
                performanceVerdict=None,interpretation="Marginal child observation only. No extrapolation to ordinary marks.")


if __name__=="__main__":
    print(json.dumps(analyze(args.directory),indent=2,allow_nan=False))
