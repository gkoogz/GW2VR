"""Where does a single-flight stereo pair spend its elapsed time?

Use the first display of each pair. Match the GPU stamp by containment
in the same worker's CPU submission, never by nearest frame or tick.
The device span includes interleaved work. The worker can run after
submission while that span is still in progress. Do not add issue or
display delay to the five phases of the cycle.
"""
from argparse import ArgumentParser
from bisect import bisect_left
from pathlib import Path
from statistics import fmean

from CopyTiming import read as trace
from MotionTiming import read as motion, percentile
from QueueTiming import metrics


TOLERANCE = .002  # milliseconds of text rounding
PHASES = ("prepare", "toGPU", "onGPU", "retire", "restart")


def match(rows, jobs, start, end):
    """Match each displayed worker pair to one issued GPU stamp, including repeats."""
    stamps = sorted((s for s in jobs if s["eye"] == 2), key=lambda s: s["issued"])
    issued = [s["issued"] for s in stamps]
    pairs = []
    last = None
    for r in rows:
        if not start <= r["s"] < end:
            continue
        if not (r["projected"] and r["geometry"] and not r["failed"] and r["adTick"] > 0):
            raise ValueError("Expected an uninterrupted, actor-enabled stereo take")
        key = tuple(r[k] for k in ("adTick", "adBegan", "adIssued", "adCompleted", "scene", "pair"))
        if last and key[0] == last[0]:
            if key != last:
                raise ValueError("A displayed pair changed after publication")
            continue
        if last and (key[0] < last[0] or key[1] < last[3] - TOLERANCE):
            raise ValueError("Worker reset or more than one pair in flight")
        last = key
        _, begin, sent, ready, _, _ = key
        idx = bisect_left(issued, begin-TOLERANCE)
        if idx >= len(stamps):
            raise ValueError("No GPU stamp for this pair")
        s = stamps[idx]
        if not (0 < begin < sent <= ready <= r["submit"]+TOLERANCE and
                s["issued"] <= s["finished"] <= sent+TOLERANCE and
                s["kind"] in (1, 2) and (idx+1 == len(stamps) or issued[idx+1] > sent+TOLERANCE)):
            raise ValueError("Missing, ambiguous or unplayable GPU interval")
        m = metrics(s)
        retire = ready - (s["end"] - s["shift"])
        if retire < -.4:
            raise ValueError("GPU clock runs beyond the completion proof")
        pairs.append(dict(id=s["id"], start=begin, ready=ready, fresh=s["kind"] == 2,
                          prepare=s["issued"]-begin, toGPU=m["wait"], onGPU=m["ms"],
                          retire=retire, issue=sent-begin, display=r["submit"]-ready))
    return pairs


def cycles(pairs):
    result = []
    skipped = 0
    for a, b in zip(pairs, pairs[1:]):
        if b["id"] <= a["id"]:
            raise ValueError("Invalid stamp order")
        if b["id"] != a["id"]+1:
            skipped += 1
            continue
        result.append(dict(a, restart=b["start"]-a["ready"], cycle=b["start"]-a["start"]))
    if not result:
        raise ValueError("No complete adjacent intervals")
    return result, skipped


def summarize(items):
    return dict(n=len(items),
                **{k: fmean(r[k] for r in items) for k in (*PHASES, "cycle", "issue", "display")},
                cycle95=percentile([r["cycle"] for r in items], .95))


def run(file, start=10., end=26.):
    if not file.name.startswith("pace-"):
        raise ValueError("Use a pace-NN.tsv file")
    stamps = file.with_name("copytime-" + file.name[5:])
    return cycles(match(motion(file), trace(stamps), start, end))


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10.)
    parser.add_argument("--end", type=float, default=26.)
    parser.add_argument("--pooled-only", action="store_true")
    args = parser.parse_args()
    samples = []
    omitted = 0

    def report(label, items, missing):
        values = summarize(items)
        print(label, "cycles", len(items), "discontinuities", missing,
              *(f"{k} {v:.3f}" for k, v in values.items() if k != "n"))

    for path in args.paths:
        for file in sorted(path.glob("pace-*.tsv")) if path.is_dir() else [path]:
            data, skips = run(file, args.start, args.end)
            if not args.pooled_only:
                report(file.stem, data, skips)
            samples.extend(data)
            omitted += skips
    if not samples:
        parser.error("No timing samples")
    report("All", samples, omitted)
    for fresh in (True, False):
        part = [s for s in samples if s["fresh"] == fresh]
        if part:
            report("Fresh" if fresh else "Repeat", part, "-")
