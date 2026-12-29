"""Find display ticks when the simulated pan moves and the presented view sticks."""
import argparse
import math
from collections import Counter
from pathlib import Path

from MotionTiming import read

# Same order as the bit mask in MotionDesk.h. Several flags can coexist.
FLAGS = ("world", "seat", "alignment", "delayed", "obstacle", "mode", "view",
         "feet", "desk", "clock", "changed", "heading", "expired", "observer", "held")


def flags(mask):
    if not 0 <= mask < (1 << len(FLAGS)) or mask != int(mask):
        raise ValueError("Unknown pan gate mask")
    return [name for i, name in enumerate(FLAGS) if int(mask) & (1 << i)] or ["open"]


def counts(rows, start=10., end=26.):
    """Count steps, elapsed display time and changed source sequences for each block."""
    window = [r for r in rows if start <= r["s"] < end]
    if len(window) < 2 or any(r["failed"] for r in window):
        raise ValueError("Incomplete display window")
    masks = Counter()
    blocks = []
    steps = stuck = 0
    last = None
    for a, b in zip(window, window[1:]):
        if b["s"] < a["s"]:
            raise ValueError("Backwards display clock")
        if not a["projected"] or not b["projected"]:
            last = None
            continue
        move = abs(math.degrees(math.remainder(b["panTarget"] - a["panTarget"], math.tau)))
        shown = abs(math.degrees(math.remainder(b["panShown"] - a["panShown"], math.tau)))
        if move > .1:
            steps += 1
        state = tuple(flags(b["panGate"])) if "panGate" in b else ("unmeasured",)
        if move <= .1 or shown >= .02:
            last = None
            continue
        masks.update(state)
        stuck += 1
        if last is None or last["flags"] != state:
            last = dict(start=a["s"], end=b["s"], flags=state, ticks=0, sources=0)
            blocks.append(last)
        last["ticks"] += 1
        last["sources"] += int(a["source"] != b["source"])
        last["end"] = b["s"]
    if not steps:
        raise ValueError("No simulated turns")
    return steps, stuck, masks, blocks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--start", type=float, default=10.)
    parser.add_argument("--end", type=float, default=26.)
    args = parser.parse_args()
    for path in args.paths:
        steps, stuck, masks, blocks = counts(read(path), args.start, args.end)
        print(path.name, f"stuck {stuck}/{steps}", dict(masks))
        for block in sorted(blocks, key=lambda v: v["ticks"], reverse=True)[:4]:
            print(f'  {block["start"]:.3f}–{block["end"]:.3f} s  '
                  f'{block["ticks"]} ticks  {block["sources"]} source changes  '
                  + " + ".join(block["flags"]))


if __name__ == "__main__":
    main()
