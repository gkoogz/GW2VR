"""Check an alternating result against the same part of the scripted turn.

Pass take files in acquisition order. Pair two adjacent takes recorded
in opposite orders, compare the same slot across them, and keep reversal
blocks intact. A close block needs both slots of a neighboring AB/BA.
"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean
from AlternatingTiming import scores, summary, close
from MotionTiming import read


def reversals(records):
    records = list(records)
    if not records or len(records) % 2:
        raise ValueError("Need complete pairs of takes")
    first, _ = records[0]
    mode, _, w, h, hz, lane = first
    for j in range(0, len(records), 2):
        (a, u), (b, v) = records[j:j+2]
        if {a, b} != {(mode, order, w, h, hz, lane) for order in (1, 2)}:
            raise ValueError("Need matching captures in opposite orders")
        if len(u) != 4 or len(v) != 4:
            raise ValueError("Four groups are required")
        # Each group is (reference, trial), already sorted by scores().
        # The reference in u and the trial in v refer to the same slot.
        yield [((x[0], y[1]), (y[0], x[1])) for x, y in zip(u, v)]


def compare(blocks, similar=False):
    blocks = [block for block in blocks if not similar or all(close(*p) for p in block)]
    if not blocks:
        raise ValueError("No comparable blocks")
    cases = [p for block in blocks for p in block]
    arm = summary(cases)
    for stats, rows in zip(arm, zip(*cases)):
        for field in ("gap95", "firstAge50", "firstAge95", "pairAge50", "pairAge95",
                      "poseCoverage"):
            stats[field] = fmean(row[field] for row in rows)
    return len(blocks), arm


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    paths = parser.parse_args().files
    if len({p.resolve() for p in paths}) != len(paths):
        raise ValueError("Duplicate takes")
    series = list(reversals(scores(read(p)) for p in paths))
    print("Takes     Pairs/s    Scenes/s   GW2/s   Age p95 ms   Gap p95 ms")
    for i, blocks in enumerate(series):
        _, (r, t) = compare(blocks)
        print(paths[2*i].stem, paths[2*i+1].stem,
              *(round(t[k]-r[k], 3) for k in ("pairs","scenes","game","age95","gap95")))
    all_blocks = sum(series, [])
    for similar in (False, True):
        if similar and not any(all(close(*p) for p in block) for block in all_blocks):
            print("No comparable blocks")
            break
        n, arms = compare(all_blocks, similar)
        print("close" if similar else "all", n, "balanced blocks")
        print(*arms[0])
        for row in arms:
            print(*(round(v, 2) for v in row.values()))


if __name__ == "__main__":
    main()
