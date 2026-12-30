"""Account for the interval from completion to the next stereo start.

Use the scene that was actually displayed. A later submission can repeat
a pair. A new pair can also draw a previous scene again. Do not charge
the latter with the previous build's timing. Stamps are monotonic ms.
"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

from CopyTiming import read as trace
from MotionTiming import percentile, read
from StereoCycle import TOLERANCE as EPS, match


SOURCE = "sdBegan sdSealed sdRead sdPublished sdPicked sdUploaded sdBuilt sdJoined".split()
GATES = "sdRequest sdFirst sdDue sdShort".split()
STEPS = "draw fence decode queue upload build wait".split()


def explain(rows, jobs, start=10, end=26):
    pairs = match(rows, jobs, start, end)
    shown = []
    for row in rows:
        if not start <= row["s"] < end:
            continue
        if "sdScene" not in row or row["sdScene"] <= 0 or row["sdScene"] != row["scene"]:
            raise ValueError("Missing timing for this scene")
        if shown and row["adTick"] == shown[-1]["adTick"]:
            if any(row[k] != shown[-1][k] for k in SOURCE + GATES):
                raise ValueError("Held pair changed receipt")
            continue
        stamp = [row[k] for k in SOURCE]
        if not (stamp[0] > 0 and stamp[-1] <= row["adIssued"] + EPS and
                all(x <= y + EPS for x, y in zip(stamp, stamp[1:]))):
            raise ValueError("Scene delivery out of order")
        if not (0 < row["sdFirst"] <= row["sdDue"] and
                0 < row["sdRequest"] <= row["adBegan"] + EPS and
                row["sdShort"] in (0, 1)):
            raise ValueError("Invalid scene gate")
        shown.append(row)
    if len(shown) != len(pairs):
        raise ValueError("Missing pair time")
    report = []
    omitted = 0
    for i, (a, b) in enumerate(zip(shown, shown[1:])):
        job, nxt = pairs[i:i+2]
        if nxt["id"] <= job["id"] or b["scene"] < a["scene"]:
            raise ValueError("Reversed time or scene")
        if nxt["id"] != job["id"] + 1:
            omitted += 1
            continue
        advanced = b["scene"] != a["scene"]
        if advanced != nxt["fresh"] or (advanced and b["sdJoined"] < b["adBegan"] - EPS):
            raise ValueError("Wrong receipt on new pair")
        if not advanced and any(a[k] != b[k] for k in SOURCE):
            raise ValueError("Redrawn scene changed receipt")
        ready, begin = a["adCompleted"], b["adBegan"]
        first, due = b["sdFirst"], b["sdDue"]
        if first < a["adBegan"] - EPS or begin < first - EPS:
            raise ValueError("Unrelated start gate")
        # Priority for overlapping delays is pacing, then work still in
        # progress, then unassigned time. Due always permits a redraw.
        gate = min(begin, max(ready, first))
        scene = min(begin, max(gate, min(due, b["sdBuilt"]) if advanced else due))
        data = dict(fresh=advanced, short=bool(b["sdShort"]), idle=begin-ready,
                    ordinary=first == due,
                    floor=gate-ready, pending=scene-gate, remainder=begin-scene,
                    spacing=begin-a["adBegan"], offer=first-a["adBegan"],
                    prior=begin-b["sdRequest"], age=b["submit"]-b["sdBegan"])
        if advanced:
            stamp = [b[k] for k in SOURCE]
            data.update(zip(STEPS, (y-x for x, y in zip(stamp, stamp[1:]))))
            # Overlap with the start gate after the previous pair completed,
            # the actual request arrived and this scene finished building.
            # Subset of floor, not another delay to add. A builder stamp
            # precedes its future becoming ready. This is an upper bound
            # for this specific request, never a forecast of faster pairs.
            data["gated"] = max(0., gate-max(ready, b["sdRequest"], b["sdBuilt"]))
            # Relative to the preceding pair, even if the new scene was
            # already available. These signed offsets can overlap.
            data.update(received=b["sdPicked"]-a["adIssued"],
                        finished=b["sdBuilt"]-ready, published=b["sdPublished"]-a["adIssued"])
        report.append(data)
    if not report:
        raise ValueError("No adjacent pairs")
    return report, omitted


def summarize(records):
    result = dict(n=len(records), fresh=sum(r["fresh"] for r in records),
                  shorter=sum(r["short"] for r in records),
                  ordinary=sum(r["ordinary"] for r in records))
    for k in dict.fromkeys(k for r in records for k in r):
        if k in ("fresh", "short", "ordinary"):
            continue
        samples = [r[k] for r in records if k in r]
        result[k] = fmean(samples)
    result["idle95"] = percentile([r["idle"] for r in records], .95)
    return result


def run(path, start=10, end=26):
    return explain(read(path), trace(path.with_name(path.name.replace("pace-", "copytime-"))), start, end)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    results = []
    for path in args.paths:
        records, omitted = run(path, args.start, args.end)
        results.extend(records)
        print(path.stem, "omitted", omitted, *(f"{k} {v:.3f}" for k, v in summarize(records).items()))
    for label, kind in (("fresh", True), ("redrawn", False)):
        part = [r for r in results if r["fresh"] == kind]
        if part:
            print(label, *(f"{k} {v:.3f}" for k, v in summarize(part).items()))
