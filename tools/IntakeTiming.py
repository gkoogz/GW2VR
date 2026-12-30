"""Locate missed scene starts and timing overlap without recording graphics data."""
import argparse
from pathlib import Path
from statistics import fmean
from MotionTiming import percentile, read

keys = ("inPosts inDue inPrimary inDual inSpaced inBusy inOther inRetired "
        "inMarker inPossible inLate inExtra inRefused prepStarted prepCompleted "
        "prepAborted prepUs prepHiddenUs").split()


def admissions(view):
    """Producer counter deltas do not require the display to see every scene."""
    if len(view) < 2 or any(k not in view[0] for k in keys):
        raise ValueError("This host did not record scene starts")
    if any(k not in r or r[k] < 0 or r[k] != int(r[k]) for r in view for k in keys):
        raise ValueError("Invalid scene-start counters")
    pairs = list(zip(view, view[1:]))
    if any(a["s"] >= b["s"] or any(a[k] > b[k] for k in keys) for a, b in pairs):
        raise ValueError("Restarted or out-of-order counters")
    n = {k: int(view[-1][k] - view[0][k]) for k in keys}
    # Atomic samples can straddle one producer action at either boundary.
    if (n["inPosts"] == 0 or n["inDue"] > n["inPosts"] + 1 or
            abs(n["inDue"] - sum(n[k] for k in keys[2:8])) > 2 or
            n["inExtra"] > n["inPossible"] + 1 or
            n["inPossible"] + n["inLate"] > n["inMarker"] + 2 or
            abs(n["prepStarted"] - n["prepCompleted"] - n["prepAborted"]) > 2):
        raise ValueError("Inconsistent scene starts or preparation completions")
    return n


def intake(rows, start=10, end=26):
    view = [r for r in rows if start <= r["s"] < end]
    if (len(view) < 3 or view[-1]["s"] - view[0]["s"] < end - start - .1 or
            any(r["failed"] or r["stage"] or not all(r[k] for k in ("thread", "geometry", "projected"))
                for r in view)):
        raise ValueError("Need an uninterrupted interval of True VR")
    n = admissions(view)
    pairs = list(zip(view, view[1:]))
    span = view[-1]["s"] - view[0]["s"]
    for key in ("scene", "source"):
        if any(b[key]-a[key] not in (0, 1) for a, b in pairs):
            raise ValueError("Skipped " + key + " ID")
    scenes = [b for a, b in pairs if b["scene"] != a["scene"]]
    if not scenes:
        raise ValueError("No new scene")
    rate = lambda t: round(t / span, 2)
    out = dict(sourceHz=rate(view[-1]["source"] - view[0]["source"]),
               scenesHz=rate(len(scenes)), pairsHz=rate(sum(a["pair"] != b["pair"] for a,b in pairs)),
               age50=round(percentile([b["sceneAge"] for b in scenes], .5), 2),
               age95=round(percentile([b["sceneAge"] for b in scenes], .95), 2),
               adjacentPct=round(100 * fmean(r["adjacent"] for r in view), 1))
    out.update({k: n[k] for k in keys[:-2]})
    for k in keys[-2:]:
        out[k] = round(n[k] / n["prepCompleted"], 1) if n["prepCompleted"] else None
    for key in ("queue", "upload", "build", "adopt"):
        ms = [r[key] for r in view if r[key] > 0]
        out[key] = round(fmean(ms), 2) if ms else None
    return out


if __name__ == "__main__":
    import csv
    import sys
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    writer = None
    for path in args.files:
        row = dict(take=path.stem, **intake(read(path), args.start, args.end))
        if not writer:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(row))
            writer.writeheader()
        writer.writerow(row)
