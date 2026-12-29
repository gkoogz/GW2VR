"""Estimate savings for exact same-offset patches on packed D3D11.1 pages."""
import argparse
from pathlib import Path

from MotionTiming import read

COLUMNS = "Pages Equal Bytes Dirty Spans Unchanged Ten Quarter Packet Us Skipped".split()


def analyze(rows, tag, start=10, end=26):
    if tag not in ("cb", "surfaceCB") or not 0 <= start < end <= 30:
        raise ValueError("Invalid page stream or time window")
    previous = first = last = None
    for r in rows:
        if not start <= r["s"] < end or not r["projected"]:
            continue
        now = {k: r[tag + k] for k in COLUMNS}
        if previous is not None:
            if any(now[k] < previous[k] for k in COLUMNS):
                raise ValueError("Counters reset during the measurement")
            # Match two consecutive samples so we don't subtract a half-written
            # set of producer counters at either end of the window.
            if previous == now:
                if first is None:
                    first = now
                last = now
        previous = now
    if first is None or first == last:
        raise ValueError("No change between stable endpoints")
    n = {k: int(last[k] - first[k]) for k in COLUMNS}
    p, b, d = n["Pages"], n["Bytes"], n["Dirty"]
    if not (p and b and b % 256 == 0 and d % 16 == 0 and
            b >= n["Packet"] >= d >= n["Spans"] * 16 and
            p >= n["Quarter"] >= n["Ten"] >= n["Equal"] >= 0):
        raise ValueError("Inconsistent counter values")
    return dict(pages=p, skipped=n["Skipped"], equal=n["Equal"], meanKiB=b/p/1024,
                dirtyPct=100*d/b, packetSavingPct=100*(1-n["Packet"]/b),
                atMost10Pct=100*n["Ten"]/p, atMost25Pct=100*n["Quarter"]/p,
                runsPerPage=n["Spans"]/p, probeUs=n["Us"]/p)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    for path in args.files:
        rows = read(path)
        for tag in ("cb", "surfaceCB"):
            result = analyze(rows, tag, args.start, args.end)
            print(path.name, tag, " ".join(f"{k}={v:.2f}" if isinstance(v, float)
                                          else f"{k}={v}" for k, v in result.items()))
