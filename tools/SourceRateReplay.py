"""Replay only the stereo source-rate guard on an uninterrupted motion take.

The timing host records the original request's predicted display time as
the pair ID in microseconds. Match it to the source serial at that request,
not the newer serial at display. An admitted request is an upper bound on
opportunities, not a predicted frame rate. Missing pairs never get invented.
"""
import argparse
from pathlib import Path
import subprocess

from MotionTiming import read


def requested(rows, start=4., end=30.):
    table = {}
    previous = 0
    last_time = last_source = 0
    trace = []
    for r in rows:
        if "predict" not in r or "requestedHz" not in r:
            raise ValueError("Need a timed headset trajectory")
        predicted = round(r["predict"] * 100)
        if predicted in table:
            raise ValueError("Duplicate headset request time")
        table[predicted] = r
        if not start <= r["s"] < end:
            continue
        if (not r["projected"] or not r["geometry"] or r["stage"] or not r["thread"]
                or r["failed"] or r["pair"] <= 0):
            raise ValueError("Expected a continuous stereo take in one world")
        if r["pair"] == previous:
            continue
        previous = r["pair"]
        # The recorder truncates to whole microseconds. Use a 10 us bin
        # and allow the two adjacent bins for opposite rounding.
        key = round(previous / 10.)
        found = [table[p] for p in (key-1, key, key+1) if p in table]
        if len(found) != 1 or abs(found[0]["predict"] * 1000 - previous) > 1.1:
            raise ValueError("Could not identify the game frame requested by this pair")
        original = found[0]
        at = r["submit"] - r["pairAge"]
        hz = original["requestedHz"]
        source = int(original["source"])
        if (at <= last_time or r["pairAge"] <= 0 or hz <= 0 or source <= 0 or
                source != original["source"] or source < last_source):
            raise ValueError("Invalid start time, period or source discontinuity")
        trace.append((at, 1, 1000./hz, source))
        last_time, last_source = at, source
    if not trace:
        raise ValueError("No requested pairs")
    return trace


def replay(binary, trace, high=False, sustained=False):
    if high and sustained:
        raise ValueError("Choose one source policy")
    data = "".join("%.4f %d %.6f %d\n" % row for row in trace)
    mode = "--supply-sustained" if sustained else "--supply-high" if high else "--supply-trace"
    run = subprocess.run([str(binary.resolve(strict=True)), mode],
                         input=data, text=True, capture_output=True, check=True, timeout=15)
    allowed, count = map(int, run.stdout.split())
    if count != len(trace) or not 0 <= allowed <= count:
        raise ValueError("Unexpected trace result")
    return allowed, count


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    policies = p.add_mutually_exclusive_group()
    policies.add_argument("--high", action="store_true", help="use the high-supply timing experiment")
    policies.add_argument("--sustained", action="store_true", help="check the sustained game rate")
    p.add_argument("pacing_tests", type=Path)
    p.add_argument("takes", nargs="+", type=Path)
    args = p.parse_args()
    for path in args.takes:
        permission, total = replay(args.pacing_tests, requested(read(path)), high=args.high, sustained=args.sustained)
        print(path.name, permission, total, "%.1f%%" % (100*permission/total))
