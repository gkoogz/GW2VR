"""Player pose timing at first appearance of each stereo pair.

Keep each transition with the second pair. This includes scene changes
and full stops even when they straddle a one-second comparison boundary.
"""
from argparse import ArgumentParser
from collections import Counter
from math import sqrt
from pathlib import Path
from statistics import fmean

from MotionTiming import read
from PoseArrivalTiming import observed
from PoseBreakTiming import summarize


def analyze(rows, start=10, end=26):
    shown = [r for r in rows if start <= r["s"] < end]
    stats = observed(shown)
    counts, _, _ = summarize(rows, start, end)
    if counts["pairs"] != stats["seenPairs"]:
        raise ValueError("Inconsistent actor sample counts")
    if stats["missing"]:
        raise ValueError("Missing pose data")
    pairs = [b for i, b in enumerate(shown) if not i or b["adTick"] != shown[i-1]["adTick"]]
    result = dict(pairs=len(pairs), movingPct=100 * counts["moving"]/len(pairs),
                  stops=counts["stops"], partial=counts["mixed"],
                  poses=fmean(r["adMembers"] for r in pairs),
                  submitted=fmean(r["adRendered"] for r in pairs),
                  gliding=fmean(r["adJoined"] for r in pairs), bound=fmean(r["adBound"] for r in pairs))
    for name in ("agePose50", "stepRms", "step95", "stepMax", "poseReverse", "sampleReverse"):
        result[name] = stats[name]
    if "adCompleteBase" in pairs[0]:
        result["localPairs"] = sum(r["adCompleteBase"] for r in pairs)
        result["localGoals"] = sum(r["adUseBase"] for r in pairs)
    if "adGapSlot" in pairs[0]:
        if len({r["adSourceBase"] for r in pairs}) != 1:
            raise ValueError("Source setting changed")
        result["source"] = pairs[0]["adSourceBase"]
        for name in ("sourcePairs", "sourceGoals", "sourceJoined", "freshStream",
                     "unselectedSibling", "unselectedSubmitted", "unselectedOnCurrent", "playerSplits"):
            result[name] = counts[name]
    if "adJSlot" in pairs[0]:
        result["surveyed"] = counts["surveyed"]
    if "adJOldN" in pairs[0]:
        result["sameRange"] = counts["sameRange"]
    # adSliding alone can refer to a part that wasn't submitted. Keep the
    # all-pair score, plus the contribution from stops to the squared error.
    errors, spikes, total = Counter(), Counter(), Counter()
    for a, b in zip(pairs, pairs[1:]):
        k = ("glide" if a["adJoined"] else "start") if b["adJoined"] else ("stop" if a["adJoined"] else "none")
        e = (b["adPose"]-a["adPose"])-(b["predict"]-a["predict"])
        errors[k] += e*e
        total[k] += 1
        spikes[k] += abs(e) > 20.
    if sum(total.values()) != stats["seenSteps"]:
        raise ValueError("Missing step")
    result["over20"] = sum(spikes.values())
    for k in ("glide", "stop", "start", "none"):
        result[k+"Count"] = total[k]
        result[k+"Rms"] = sqrt(errors[k]/total[k]) if total[k] else None
        result[k+"Loss"] = 100*errors[k]/sum(errors.values()) if sum(errors.values()) else 0.
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    report = []
    for path in args.paths:
        for file in sorted(path.glob("pace-*.tsv")) if path.is_dir() else [path]:
            try:
                report.append((file.stem, analyze(read(file), args.start, args.end)))
            except (ValueError, KeyError, OSError) as exc:
                parser.error(f"{file.name}: {exc}")
    keys = dict.fromkeys(k for _, row in report for k in row)
    print("take", *keys, sep="\t")
    for name, row in report:
        print(name, *(round(row[k], 3) if row.get(k) is not None else "-" for k in keys), sep="\t")
