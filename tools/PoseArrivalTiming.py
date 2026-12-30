"""Compare two pose playout clocks at the exact same observed stereo pair times."""
from argparse import ArgumentParser
from math import sqrt
from pathlib import Path
from statistics import fmean, pstdev

from MotionTiming import read, percentile


def observed(shown):
    """Score first display of every measured pair, including regressions.

    adTime is sampled before choosing the goal. Its publisher can finish
    a little later. Report the race, never adjust either endpoint or grant
    credit in the counterfactual arrival model. Keep pauses and changes of
    scene in the visible result. Never bridge an unobserved pair.
    """
    pairs = []
    keys = ("adSample", "adPose", "adTime", "adPublication", "scene")
    for r in shown:
        if not r["projected"] or r["failed"] or not r["adTick"]:
            raise ValueError("Need an uninterrupted displayed actor trace")
        if pairs:
            prev = pairs[-1]
            if r["adTick"] == prev["adTick"]:
                if any(r[k] != prev[k] for k in keys):
                    raise ValueError("Actor changed on a held stereo pair")
                continue
            if r["adTick"] < prev["adTick"] or r["predict"] <= prev["predict"]:
                raise ValueError("Display timeline reset")
        pairs.append(r)
    def measured(r):
        return r["adPose"] > 0 and r["adSample"] > 0 and r["adTime"] > 0
    have = [r for r in pairs if measured(r)]
    if any(r["adPose"] > r["adSample"]+.002 or r["adPose"] > r["predict"] for r in have):
        raise ValueError("Actor clock beyond available pose")
    steps = [(a, b) for a, b in zip(pairs, pairs[1:]) if measured(a) and measured(b)]
    if not steps:
        raise ValueError("No consecutive observed poses")
    changes = [b["adPose"]-a["adPose"] for a,b in steps]
    errors = [abs(delta-(b["predict"]-a["predict"])) for delta,(a,b) in zip(changes,steps)]
    skew = [r["adPublication"]-r["adTime"] for r in have if r["adPublication"] > r["adTime"]]
    return dict(seenPairs=len(pairs), missing=len(pairs)-len(have), seenSteps=len(steps),
                agePose50=percentile([r["predict"]-r["adPose"] for r in have], .5),
                stepRms=sqrt(fmean(v*v for v in errors)), step95=percentile(errors, .95),
                stepMax=max(errors), poseReverse=sum(x < -.002 for x in changes),
                sampleReverse=sum(b["adSample"] < a["adSample"]-.002 for a,b in steps),
                poseRace=len(skew), raceMax=max(skew, default=0.))


def analyze(data, start=10., end=26.):
    shown = [r for r in data if start <= r["s"] < end]
    if len(shown) < 2 or any(r["failed"] or not r["projected"] for r in shown):
        raise ValueError("Interrupted display sample")
    if not all("adTime" in r and r.get("adTick", 0) > 0 and "predict" in r for r in shown):
        raise ValueError("Need a continuous pose clock recording")
    # 'source' is the latest game post. It can change while the display is
    # still showing the previous pair, or stay fixed across two new pairs.
    pairs = []
    for row in shown:
        if not pairs or row["adTick"] != pairs[-1]["adTick"]:
            if pairs and row["adTick"] < pairs[-1]["adTick"]:
                raise ValueError("Pair clock reset")
            pairs.append(row)
        elif any(row[k] != pairs[-1][k] for k in ("adTime", "adSample", "adPose", "adShadow", "adSliding")):
            raise ValueError("A repeated display changed its pose")
    selected = [r for r in pairs if r["adSliding"] and r["adTime"] > 0]
    if any(r[k] > r["adSample"] + .002 for r in selected for k in ("adPose", "adShadow")):
        raise ValueError("Playout beyond a confirmed pose")
    timeline = [(a, b) for a, b in zip(pairs, pairs[1:])
                if a["adTime"] > 0 and 1 < b["adTime"] - a["adTime"] <= 66
                and 0 < b["predict"] - a["predict"] <= 100 and b["adSample"] >= a["adSample"]]
    intervals = [(a, b) for a, b in timeline if a["adSliding"] and b["adSliding"]]
    if len(intervals) < 2:
        raise ValueError("Too few adjacent player poses with active smoothing")
    metrics = {"pairs": len(pairs), "eligible": len(selected), "steps": len(intervals),
               "credited": sum(b["adSample"] != a["adSample"] and b["adCredit"] > 0 for a, b in intervals)}
    def error(key, steps):
        return round(sqrt(fmean(((b[key]-a[key])-(b["predict"]-a["predict"]))**2 for a, b in steps)), 3)
    metrics.update(allSteps=len(timeline), allDisplayRms=error("adPose", timeline),
                   allBackwards=sum(b["adPose"] < a["adPose"]-.002 for a, b in timeline),
                   interruptions=sum(bool(a["adSliding"]) and not b["adSliding"] for a, b in timeline))
    for key, name in (("adPose", "regular"), ("adShadow", "arrival")):
        lag = [r["adTime"] - r[key] for r in selected]
        speed = [(b[key] - a[key]) / (b["adTime"] - a["adTime"]) for a, b in intervals]
        metrics.update({name + "MeanMs": round(fmean(lag), 2), name + "95Ms": round(percentile(lag, .95), 2),
                        name + "SpeedSD": round(pstdev(speed), 3), name + "Reversed": sum(v < 0 for v in speed),
                        name + "Still": sum(abs(v) < .05 for v in speed),
                        name + "Fast": sum(v > 1.5 for v in speed),
                        name + "DisplayRms": error(key, intervals)})
    return metrics


if __name__ == "__main__":
    import csv
    import sys
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    args = parser.parse_args()
    writer = None
    for path in args.files:
        row = dict(take=path.stem, **analyze(read(path)))
        if writer is None:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(row))
            writer.writeheader()
        writer.writerow(row)
