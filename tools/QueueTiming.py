"""Compare CPU submission, outstanding GPU spans and display waits.

This is an offline reader. Game pictures are allowed to run more slowly
only in the simulator. A game timestamp range overlapping a VR pair does
not imply either queue was doing useful work for that entire time.
"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

from CopyTiming import read, merge, overlap, analyze
from MotionTiming import read as motion, percentile


def metrics(row):
    a,b = row["start"],row["end"]
    issue,last = row["issued"],row["finished"]
    # DXGI adapter calibration is sampled every 32 intervals. If missing
    # or inconsistent, refuse the latency measurement instead of guessing
    # the alignment from the fastest submission.
    delta = row["shift"]
    if not delta or a < issue + delta - 0.4 or b > row["seen"] + delta + 0.4:
        raise ValueError("No consistent adapter clock calibration")
    return dict(ms=b-a, issue=last-issue, wait=a-issue-delta, lag=b-last-delta)

def describe(rows, start, end):
    duplicate,_,_,rates = analyze(rows,start,end)
    if duplicate:
        raise ValueError("Duplicated work in isolation run")
    selected = [r for r in rows if start <= r["issued"] < end]
    limits = {r["limit"] for r in selected}
    if len(limits) != 1:
        raise ValueError("Mixed frame pacing")
    game = merge((r["start"],r["end"]) for r in rows if not r["eye"])
    display = merge((r["start"],r["end"]) for r in rows if r["eye"] == 1)
    # 'Alone' means no overlap with stamped WORLD work from GW2.
    # The display still runs and some game draws fall outside the stamps.
    groups = {}
    for r in selected:
        m = metrics(r)
        if r["eye"] == 2:
            covered = overlap(game,r["start"],r["end"])
            m.update(game=covered,display=overlap(display,r["start"],r["end"]))
            name = {1:"repeat",2:"fresh",3:"empty"}[r["kind"]]
            groups.setdefault(name,[]).append(m)
            if covered == 0:
                groups.setdefault(name+" alone",[]).append(m)
            elif covered >= .9 * m["ms"]:
                groups.setdefault(name+" busy",[]).append(m)
        elif r["eye"]:
            groups.setdefault("display",[]).append(m)
        elif r["vertices"]:
            groups.setdefault("full game",[]).append(m)
    return limits.pop(), rates, groups


def report(file):
    steady = [r for r in motion(file.with_name(file.name.replace("copytime-","pace-"))) if 10 <= r["s"] < 26]
    if len(steady) < 100 or any(not r["projected"] or r["failed"] or
                               not r["geometry"] or not r["thread"] for r in steady):
        raise ValueError("Missing or interrupted threaded session")
    limit,rates,groups = describe(read(file), steady[0]["submit"], steady[-1]["submit"])
    print(file.name,"limit",limit,"game/display/pair per second",*(round(v,1) for v in rates))
    for name in sorted(groups):
        g = groups[name]
        print(f"{name:12s} {len(g):4d}",*(f"{k} {fmean(r[k] for r in g):.2f}" for k in g[0]),
              "wait90/99",*(round(percentile([r["wait"] for r in g],q),2) for q in (.90,.99)))


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths",nargs="+",type=Path)
    for file in parser.parse_args().paths:
        report(file)
