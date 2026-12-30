"""Compare the renderer within the same moving take, in alternating two-second windows.

Each arm allows a quarter of a second for earlier work to drain before
the first scored submission. Report the matched subset separately.
"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean
from collections import defaultdict
from MotionTiming import read, report
from DriverCost import analyze as driver
from SceneTiming import measure


def windows(data):
    schedule = (1,2,2,1,1,2,2,1)
    result = []
    for slot, first in enumerate(schedule):
        a = 9.75 + slot*2
        rows = [r for r in data if a+.25 <= r["s"] < a+2.]
        if len(rows) < 2 or rows[0]["s"]>a+.30 or rows[-1]["s"]<a+1.95:
            raise ValueError("Short crossover interval")
        cross = rows[0]["sfCross"]
        trial = rows[0]["sfExperiment"]
        on = first == cross
        if (cross not in (1,2) or trial not in (1,2,3,4,5,6) or
            any(r["sfMode"] != (trial if on else 0) or r["sfCross"]!=cross or
                r["sfExperiment"]!=trial or r["failed"] or r["stage"] or not r["projected"]
                or not r["geometry"] or not r["thread"] for r in rows)):
            raise ValueError("Interrupted crossover")
        result.append((on, a+.25, a+2., rows))
    return result


def scores(data):
    blocks = windows(data)
    signature = {(r["sfExperiment"],r["sfCross"],r["w"],r["h"],r["requestedHz"],r["tlMode"])
                 for _,_,_,part in blocks for r in part}
    if len(signature) != 1 or any(not x["w"] or not x["h"] for _,_,_,part in blocks for x in part):
        raise ValueError("Inconsistent mode or size")
    def score(on, a, b, part):
        sample = measure(part,a,b)
        game = report(part,a,b,pan=True)
        c = driver(part,a,b)
        sample.update(active=on, stuck=game[-5], panStep=float(game[-4]),
                      swaps=c["swapWaits"], swapMs=c["swapMs"], guard=c["guarded"],
                      handoffs=c["calls"], submitMs=c["flushMs"], cycle=c["cycleMs"],
                      interior=sum(r["interior"]>0 for r in part))
        return sample
    values = [score(*w) for w in blocks]
    pairs = [tuple(sorted(values[i:i+2],key=lambda r:r["active"])) for i in range(0,8,2)]
    return signature.pop(), pairs


def close(ref,trial):
    def same(key, tolerance):
        return abs(trial[key]-ref[key]) <= trial[key]*tolerance
    return (same("draws",.1) and same("tileMiB",.15) and
            abs(trial["poseCoverage"]-ref["poseCoverage"])<=10)


def summary(pairs):
    counts = ("long","swaps","stuck","interior","guard","sourceBreaks","sceneBreaks")
    fields = ("draws","tileMiB","game","pairs","scenes","age50","age95","pairGap95","handoffs","submitMs","cycle","panStep") + counts
    return [{k:(sum if k in counts else fmean)(row[k] for row in arm) for k in fields}
            for arm in zip(*pairs)]

if __name__=="__main__":
    parser=ArgumentParser(description=__doc__)
    parser.add_argument("paths",nargs="+",type=Path)
    args=parser.parse_args()
    groups=defaultdict(list)
    for f in args.paths:
        for path in sorted(f.glob("pace-*.tsv")) if f.is_dir() else [f]:
            (mode, phase, w, h, hz, lane), matches=scores(read(path))
            groups[mode,w,h,hz,lane].extend(matches)
            a,b=summary(matches)
            print(path.stem, mode, phase, *(round(b[k]-a[k],2) for k in ("pairs","scenes","age95","long")))
    for key, matches in groups.items():
        for label, cases in (("all",matches),("close",[p for p in matches if close(*p)])):
            if not cases:
                continue
            a,b=summary(cases)
            print(key,label,len(cases),"wins",sum(y["pairs"]>x["pairs"] for x,y in cases))
            print(*a)
            for row in (a,b):
                print(*(round(v,2) for v in row.values()))
