"""Compare two pose playout clocks at the exact same observed stereo pair times."""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean, pstdev

from MotionTiming import read, percentile


def analyze(data, start=10., end=26.):
    shown = [r for r in data if start <= r["s"] < end]
    if len(shown) < 2 or any(r["failed"] or not r["projected"] for r in shown):
        raise ValueError("Interrupted display sample")
    pairs = []
    for row in shown:
        if not pairs or row["source"] != pairs[-1]["source"]:
            pairs.append(row)
    if "adTime" not in pairs[0]:
        raise ValueError("Need a pose clock recording")
    selected = [r for r in pairs if r["adSliding"] and r["adTime"] > 0]
    if any(r[k] > r["adSample"] + .002 for r in selected for k in ("adPose", "adShadow")):
        raise ValueError("Playout beyond a confirmed pose")
    intervals = [(a, b) for a, b in zip(pairs, pairs[1:])
                 if a["adSliding"] and b["adSliding"] and a["adTime"] > 0
                 and b["source"] == a["source"] + 1 and 1 < b["adTime"] - a["adTime"] <= 66
                 and b["adSample"] >= a["adSample"]]
    if len(intervals) < 2:
        raise ValueError("Too few adjacent player poses with active smoothing")
    metrics = {"pairs": len(pairs), "eligible": len(selected), "steps": len(intervals),
               "credited": sum(b["adSample"] != a["adSample"] and b["adCredit"] > 0 for a, b in intervals)}
    for key, name in (("adPose", "regular"), ("adShadow", "arrival")):
        lag = [r["adTime"] - r[key] for r in selected]
        speed = [(b[key] - a[key]) / (b["adTime"] - a["adTime"]) for a, b in intervals]
        metrics.update({name + "MeanMs": round(fmean(lag), 2), name + "95Ms": round(percentile(lag, .95), 2),
                        name + "SpeedSD": round(pstdev(speed), 3), name + "Reversed": sum(v < 0 for v in speed),
                        name + "Still": sum(abs(v) < .05 for v in speed),
                        name + "Fast": sum(v > 1.5 for v in speed)})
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
