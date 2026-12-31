"""Partition GW2 and stereo GPU stamps, counting constant staging per picture.

A stamp measures elapsed time. The GPU can interleave the queues or sit
idle inside a span. Subtract the union of the two VR queues once, then
describe the remainder. Never call that difference the cost of the
copies. Only an interleaved duplicate-copy control measures sensitivity.
"""
from argparse import ArgumentParser
from csv import DictReader
from math import isfinite
from pathlib import Path
from statistics import fmean, median


def read(path):
    with path.open(encoding="ascii") as file:
        lines = file.read().splitlines()
    if len(lines) < 3 or lines[-1] != "# dropped 0":
        raise ValueError("Missing or incomplete copy ledger")
    result = []
    for line in DictReader(lines[:-1], delimiter=" "):
        row = {name: float(value) if name in ("issued", "start", "end", "seen", "finished", "handed", "shift")
               else int(value) for name, value in line.items()}
        if not all(isfinite(v) and (name == "shift" or v >= 0) for name,v in row.items()):
            raise ValueError("Bad timestamp or count")
        if "finished" in row and not (row["issued"] <= row["handed"] <= row["finished"] <= row["seen"]
               and row["limit"] in (0,1,17,22,28,30,53,81) and
               (row["kind"] in (1,2,3) if row["eye"] == 2 else row["kind"] == 0)):
            raise ValueError("Invalid queue issue or experiment")
        if not (row["start"] < row["end"] and row["issued"] <= row["seen"] and
                row["eye"] in (0, 1, 2) and row["twice"] in (0, 1)):
            raise ValueError("Invalid span")
        result.append(row)
    return result


def merge(intervals):
    spans = []
    for a,b in sorted(intervals):
        if spans and a <= spans[-1][1]:
            spans[-1] = spans[-1][0], max(b, spans[-1][1])
        else:
            spans.append((a,b))
    return spans


def overlap(spans, a, b):
    return sum(min(y,b)-max(x,a) for x,y in spans if x < b and y > a)


def analyze(rows, start, end):
    if end <= start:
        raise ValueError("Empty timing interval")
    channels = [sorted((r for r in rows if r["eye"] == k), key=lambda r: r["start"]) for k in range(3)]
    if min(map(len,channels)) < 3:
        raise ValueError("Missing GW2, display or worker channel")
    # Each start is stamped after issue. Detect incompatible device clock
    # origins without treating QPC as a clock shared with the graphics card.
    offsets = [min(r["start"]-r["issued"] for r in ch) for ch in channels]
    if max(offsets) - min(offsets) > 100:
        raise ValueError("GPU clock origins disagree")
    subset = [[r for r in ch if start <= r["issued"] < end] for ch in channels]
    if any(not ch for ch in subset):
        raise ValueError("Incomplete steady-state interval")
    for ch in subset:
        if any(b["id"] != a["id"]+1 or b["start"] < a["end"] for a,b in zip(ch,ch[1:])):
            raise ValueError("Missing, overlapping or reordered stamps")
    vr = merge((r["start"],r["end"]) for ch in channels[1:] for r in ch)
    game = subset[0]
    for ch in channels[1:]:
        if ch[0]["start"] > game[0]["start"] or ch[-1]["end"] < game[-1]["end"]:
            raise ValueError("Game interval not bracketed by both VR streams")
    buckets = {"world": [], "animation": [], "other": []}
    duplicate = game[0]["twice"]
    for r in game:
        if r["twice"] != duplicate or r["duplicates"] != duplicate*r["copies"]:
            raise ValueError("Partial or mixed duplicate work")
        if r["immutable"] > r["known"] or r["aliases"] > r["known"] or r["known"] > r["copies"]:
            raise ValueError("Invalid binding census")
        key = "world" if r["vertices"] else "animation" if r["poses"] else "other"
        buckets[key].append(dict(r, ms=r["end"]-r["start"]-overlap(vr,r["start"],r["end"])))
    # Keep edge spans for clipping. Time shares use exactly the window
    # bracketed by the first and last game picture, even if either queue
    # had work already in flight.
    t0,t1 = game[0]["start"],game[-1]["end"]
    seconds = (t1-t0)/1000
    times = dict(game=sum(r["ms"] for bucket in buckets.values() for r in bucket)/seconds,
                 vr=overlap(vr,t0,t1)/seconds)
    for label,ch in zip(("display","worker"),channels[1:]):
        times[label] = overlap([(r["start"],r["end"]) for r in ch],t0,t1)/seconds
    return duplicate, buckets, times, [len(ch)*1000/(end-start) for ch in subset]


def report(file):
    from MotionTiming import read as pace
    path = file.with_name(file.name.replace("copytime-","pace-"))
    steady = [r for r in pace(path) if 10 <= r["s"] < 26]
    if len(steady) < 100 or any(not r["projected"] or r["failed"] for r in steady):
        raise ValueError("Missing or interrupted steady interval")
    dup,buckets,times,rates = analyze(read(file), steady[0]["submit"], steady[-1]["submit"])
    print(file.name,"copies",1+dup,"frames/s game, display, pair",*(round(v,2) for v in rates),
          "ms/s", {k:round(v,1) for k,v in times.items()})
    for k,b in buckets.items():
        if not b:
            continue
        print(k,len(b),"ms median",round(median(r["ms"] for r in b),3),"mean",
              {key:round(fmean(r[key] for r in b),3) for key in ("ms","copies","bytes","fallback",
                  "known","immutable","aliases","pages")})


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths",nargs="+",type=Path)
    for file in parser.parse_args().paths:
        report(file)
