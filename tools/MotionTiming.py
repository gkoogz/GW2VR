"""Summarize local motion-host telemetry. No image access or file writes."""
import argparse
import math
from pathlib import Path
from statistics import fmean, median

DISPLAY_RATES = {"sixty": 60, "seventytwo": 72, "eighty": 80, "ninety": 90, "hundred": 100,
                 "onetwenty": 120, "onefortyfour": 144}


def percentile(values, q):
    ordered = sorted(values)
    pos = (len(ordered) - 1) * q
    lo, hi = math.floor(pos), math.ceil(pos)
    return ordered[lo] + (ordered[hi] - ordered[lo]) * (pos - lo)


def read(path):
    with path.open(encoding="ascii") as stream:
        keys = stream.readline().split()
        required = "s submit projected stage geometry thread scene source pair pairAge sceneAge fresh failed w h"
        if len(keys) != len(set(keys)) or not set(required.split()).issubset(keys):
            raise ValueError("Unknown timing file format")
        rows = []
        for line, text in enumerate(stream, 2):
            cells = list(map(float, text.split()))
            if len(cells) != len(keys) or not all(map(math.isfinite, cells)):
                raise ValueError(f"Incomplete timing data at row {line}")
            rows.append(dict(zip(keys, cells)))
    if not rows or rows[-1]["s"] < 29.9:
        raise ValueError("The 30 second sample did not finish")
    return rows


def pan_errors(shown):
    """Compare requested and displayed mouse angles on the same XR clock."""
    if not all(k in shown[0] for k in ("panTarget", "panShown", "panNative")):
        raise ValueError("A simulated mouse trajectory is required")
    def delta(a, b):
        return math.degrees(math.remainder(b - a, math.tau))

    steps, errors, moves, left = [], [], [], []
    for a, b in zip(shown, shown[1:]):
        target = delta(a["panTarget"], b["panTarget"])
        actual = delta(a["panShown"], b["panShown"])
        if abs(target) > .1:
            steps.append(abs(actual - target))
            moves.append(abs(actual))
        errors.append(abs(delta(b["panTarget"], b["panShown"])))
        left.append(abs(delta(b["panNative"], b["panShown"])))
    if len(steps) < 40:
        raise ValueError("Too little mouse motion in this window")
    return (len(steps), sum(m < .02 for m in moves), f"{fmean(steps):.3f}",
            f"{percentile(steps, .95):.3f}", f"{fmean(errors):.3f}", f"{max(left):.3f}")


def report(data, start, end, *, pan=False, coverage=False):
    window = [r for r in data if start <= r["s"] < end]
    shown = [r for r in window if r["projected"]]
    if len(shown) < 2:
        raise ValueError("Not enough projected pairs")
    if any(r["failed"] for r in window):
        raise ValueError("Renderer failure during the sample")
    modes = {(r["geometry"], r["thread"], r["w"], r["h"]) for r in shown}
    if len(modes) != 1:
        raise ValueError("Mixed modes or sizes in a single sample")
    geometry, worker, w, h = next(iter(modes))
    mode = "depth" if not geometry else "worker" if worker else "direct"
    rates = {r.get("requestedHz", 90) for r in shown}
    if len(rates) != 1 or not rates.issubset(DISPLAY_RATES.values()):
        raise ValueError("Mixed or unknown headset periods")
    target = int(rates.pop())
    frames = list(zip(shown, shown[1:]))
    dt = [b["submit"] - a["submit"] for a, b in frames]
    if min(dt) <= 0:
        raise ValueError("Non-monotonic submission clock")
    scale = 1000 / sum(dt)
    if not all(r["fresh"] in (0, 1) for r in shown):
        raise ValueError("Invalid pair flag")

    def changes(column):
        return sum(b[column] != a[column] for a, b in frames) * scale

    def mid(column):
        return median(r[column] for r in shown)

    def fmt(number):
        return f"{number:.2f}" if number is not None else "-"

    result = (mode, f"{int(w)}x{int(h)}", target, len(shown), len(window) - len(shown),
            fmt(len(dt) * scale), fmt(percentile(dt, .99)), sum(t > 1500 / target for t in dt),
            fmt(changes("source")), fmt(sum(b["fresh"] for _, b in frames) * scale if worker and geometry else None),
            fmt(changes("scene") if geometry else None),
            fmt(mid("pairAge") if worker and geometry else None),
            fmt(mid("sceneAge") if geometry else None))
    if pan:
        result += pan_errors(shown)
    if coverage:
        if not geometry or not worker or not {"outside", "interior", "turnDeg"} <= set(shown[0]):
            raise ValueError("Coverage requires a worker trial with angular measurements")
        result += (sum(r["outside"] > 0 for r in shown), sum(r["interior"] > 0 for r in shown),
                   f"{100 * fmean(r['outside'] for r in shown) / 2048:.4f}",
                   fmt(percentile([r["turnDeg"] for r in shown], .95)))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    parser.add_argument("--pan", action="store_true", help="Report simulated mouse turn errors in degrees")
    parser.add_argument("--coverage", action="store_true", help="Report rotation-only overlap on the two 32x32 grids")
    args = parser.parse_args()
    if not (0 <= args.start < args.end <= 30):
        parser.error("Select a window within the 30 second measurement")
    columns = "file mode size targetHz shown skipped Hz p99ms gaps>1.5x source/s worker/s scenes/s pairAgeMs sceneAgeMs"
    if args.pan:
        columns += " moving held meanStepError p95StepError meanAngleError maxCorrection"
    if args.coverage:
        columns += " edgeFrames innerFrames missedDirectionsPct p95HeadDeltaDeg"
    print(columns)
    for path in args.paths:
        try:
            print(path.name, *report(read(path), args.start, args.end, pan=args.pan, coverage=args.coverage))
        except (ValueError, OSError) as exc:
            parser.error(f"{path.name} {exc}")
