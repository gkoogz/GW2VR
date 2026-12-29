"""Audit what changed when the simulator removed world work. No files written."""
import argparse
import csv
from pathlib import Path
from statistics import fmean
import sys

from MotionTiming import percentile, read


def summarize(rows, start=10., end=26.):
    rows = [r for r in rows if start <= r["s"] < end]
    if (len(rows) < 3 or rows[-1]["s"] - rows[0]["s"] < end - start - .1 or
            any(r["failed"] or r["stage"] or not r["projected"] or not r["geometry"] or not r["thread"]
                for r in rows)):
        raise ValueError("Not a full uninterrupted True VR measurement")
    mode = ("fixedPixels", "halfPixels", "newOnly", "captureOnly", "sameView", "workerWidth", "w", "h", "requestedHz")
    if any(k not in rows[0] for k in mode):
        raise ValueError("Missing cost controls")
    if len(set(tuple(r[k] for k in mode) for r in rows)) != 1:
        raise ValueError("Changed resolution or mode within the sample")
    extra = ("quietWait", "freePair")
    if any(r.get(k, 0) != rows[0].get(k, 0) for k in extra for r in rows):
        raise ValueError("Changed redraw policy within the sample")
    quiet, independent = (rows[0].get(k, 0) for k in extra)
    fixed, half, fresh, empty, same, w, out, h, hz = (rows[0][k] for k in mode)
    if (same or not fixed or (empty and (half or fresh)) or
            w != round(out * (.5 ** .5 if half else 1.0)) or out != h or not w):
        raise ValueError("Expected fixed stereo and the requested square worker surfaces")
    steps = list(zip(rows, rows[1:]))
    span = rows[-1]["s"] - rows[0]["s"]
    counters = ["submit", "s", "scene", "source", "pair", "heldStarts", "redraws", "emptyEyes"]
    if any(any(b[k] < a[k] for k in counters) or b["submit"] == a["submit"] or b["s"] == a["s"]
           for a, b in steps):
        raise ValueError("Discontinuous sample")

    def count(k):
        return int(rows[-1][k] - rows[0][k])

    def rate(k):
        return sum(b[k] != a[k] for a, b in steps) / span

    def p(k, q=.95):
        return percentile([r[k] for r in rows], q)

    if bool(empty) != bool(count("emptyEyes")) or (not (fresh or quiet) and count("heldStarts")):
        raise ValueError("Timing arm did not match counters")
    part = [r["gpu"] for r in rows if r["gpu"] > 0]
    values = dict(width=w, newOnly=fresh, quiet=quiet, independent=independent,
                  clearOnly=empty, Hz=hz, shown=len(steps)/span,
                  late=sum(b["submit"] - a["submit"] > 1500/hz for a,b in steps),
                  posts=rate("source"), scenes=rate("scene"), pairs=rate("pair"),
                  missedSources=count("source") - round(rate("source") * span),
                  missedScenes=count("scene") - round(rate("scene") * span),
                  held=count("heldStarts"), forced=count("redraws"), emptyEyes=count("emptyEyes"),
                  adjacent=100*fmean(r["adjacent"] for r in rows), calls=fmean(r["calls"] for r in rows),
                  gpuSpan=fmean(part) if part else 0., scene50=p("sceneAge", .5), scene95=p("sceneAge"),
                  pair95=p("pairAge"), turn95=p("turnDeg"), move95=p("moveMM"),
                  edge=sum(r["outside"] > 0 for r in rows), core=sum(r["interior"] > 0 for r in rows))
    return {k: round(v, 2) for k,v in values.items()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--start", type=float, default=10.)
    parser.add_argument("--end", type=float, default=26.)
    opts = parser.parse_args()
    writer = None
    for path in opts.files:
        row = dict(take=path.stem, **summarize(read(path), opts.start, opts.end))
        if not writer:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(row), lineterminator="\n")
            writer.writeheader()
        writer.writerow(row)
