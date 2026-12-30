"""Does submitting desktop work just after a display flush reduce display wait?"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean
from CopyTiming import read, merge, overlap, analyze
from MotionTiming import read as motion, percentile
from QueueTiming import metrics


def examine(samples, a, b):
    twice, _, _, rates = analyze(samples, a, b)
    if twice:
        raise ValueError("Isolated duplicate work")
    during = [r for r in samples if a <= r["issued"] < b]
    if any(r["limit"] for r in during):
        raise ValueError("Unexpected game pacing")
    # Count unfinished pairs, including submitted work that hasn't started.
    # Give the first and last rows a full second of context on both sides.
    spans = []
    for r in samples:
        if r["eye"] == 2 and a-1000 <= r["issued"] < b+1000:
            metrics(r)
            spans.append((r["issued"], r["end"]-r["shift"]))
    pairs = merge(spans)
    if not pairs:
        raise ValueError("No overlapping pair records")
    offers = released = late = cost = 0
    delays, free, tail = [], [], []
    for r in during:
        if r["eye"] == 0:
            n = r.get("released", 0)
            if r.get("offers", 0) < n or r.get("lateUs", 0) > n*1500 or (not n and r.get("flushUs", 0)):
                raise ValueError("Bad release counts")
            offers += r.get("offers", 0)
            released += n
            late += r.get("lateUs", 0)
            cost += r.get("flushUs", 0)
        elif r["eye"] == 1:
            delay = metrics(r)
            delays.append(delay["wait"])
            tail.append(delay["lag"])
            if not overlap(pairs, r["issued"], r["issued"]+max(0.001, delay["wait"])):
                free.append(delay["wait"])
    if not delays or not free:
        raise ValueError("Missing display control")
    return dict(sends=released, offers=offers, delayUs=late/max(1,released), cpuUs=cost/max(1,released),
                idle=len(free), total=len(delays), idle90=percentile(free,.9),
                all90=percentile(delays,.9), all99=percentile(delays,.99), avg=fmean(delays),
                late90=percentile(tail,.9), late99=percentile(tail,.99),
                gameHz=rates[0], displayHz=rates[1], pairsHz=rates[2])


def run(file):
    rows = [r for r in motion(file.with_name(file.name.replace("copytime-","pace-"))) if 10<=r["s"]<26]
    if len(rows)<100 or any(not r["projected"] or r["failed"] or not r["geometry"] or not r["thread"] for r in rows):
        raise ValueError("Missing or interrupted threaded display")
    values = examine(read(file), rows[0]["submit"], rows[-1]["submit"])
    values.update(gaps=sum(y["submit"]-x["submit"]>1500/x["requestedHz"] for x,y in zip(rows,rows[1:])))
    return values


if __name__ == "__main__":
    parser=ArgumentParser(description=__doc__)
    parser.add_argument("paths",nargs="+",type=Path)
    header=True
    for path in parser.parse_args().paths:
        try:
            summary=run(path)
        except ValueError as failure:
            print(path.name, "excluded", failure)
            continue
        if header:
            print("file", *summary)
            header=False
        print(path.name, *(round(x,2) for x in summary.values()))
