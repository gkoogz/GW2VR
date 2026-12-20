"""Paired depth-only audit of a FASTWALK caster run. Requires NumPy.

    python tools/MeasureRearLandmarks.py ../run5/eyes [../run6/eyes] [--json]

Each binary holds reversed native depth immediately before and after the
caster pass. Earlier simulator builds with the same filenames measured a
different comparison. The region labels identify screen locations only.
The avatar moves, and the measurements cannot identify individual objects.
"""
import argparse
import json
from pathlib import Path

import numpy as np

W, H = 1120, 1000
KEYS = {28: "stationary", 106: "moving", 126: "stopped"}
# Half-open bounds x0, x1, y0, y1 and axial depth limit in metres.
# Gate and road match the original four-direction trace. The upper band
# splits at the gate edges. Never sum the gate and its two component rows.
REGIONS = {
    "upper left": (0, 360, 200, 350, 125),
    "upper center": (360, 760, 200, 350, 125),
    "upper right": (760, W, 200, 350, 125),
    "middle gate": (360, 760, 350, 500, 125),
    "full gate": (360, 760, 200, 500, 125),
    "road": (400, 720, 510, 820, 50),
    "whole frame": (0, W, 0, H, 125),
}
NOTE = ("Both eyes pooled. Distance is axial, measured in metres. "
        "The gain counts previously clear or more distant pixels that enter "
        "the indicated range after the caster pass. These fixed rectangles "
        "may include sky and adjacent surfaces. They cannot prove landmark "
        "identity, freshness or correctness. Summary pools three snapshots.")


def count_pair(folder, key):
    counts = {name: [0, 0, 0] for name in REGIONS}
    for eye in "LR":
        path = folder / f"depth{key}-{eye}.bin"
        if path.stat().st_size != 2 * W * H * 4:
            raise ValueError(f"Unexpected plane size in {path}")
        pair = np.memmap(path, mode="r", dtype="<f4", shape=(2, H, W))
        if not np.isfinite(pair).all() or pair.min() < 0 or pair.max() > 1:
            raise ValueError(f"Invalid native depth in {path}")
        if np.any(pair[1] < pair[0]):
            raise ValueError(f"Depth receded during the additive caster pass in {path}")
        for name, (x0, x1, y0, y1, limit) in REGIONS.items():
            before, after = pair[:, y0:y1, x0:x1] > .08 / limit
            row = counts[name]
            row[0] += before.size
            row[1] += int(before.sum())
            row[2] += int(after.sum())
    return counts


def describe(counts):
    rows = {}
    for name, (n, before, after) in counts.items():
        rows[name] = dict(pixels=n, before=before, after=after, added=after-before,
                          before_pct=round(100*before/n, 4), after_pct=round(100*after/n, 4),
                          added_pp=round(100*(after-before)/n, 4))
    return rows


def audit(folder):
    moments = {f"{key} {phase}": count_pair(folder, key) for key, phase in KEYS.items()}
    moments["summary"] = {name: [sum(column) for column in zip(*(m[name] for m in moments.values()))]
                          for name in REGIONS}
    return {label: describe(counts) for label, counts in moments.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eyes", type=Path, nargs="+")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    runs = {str(folder): audit(folder) for folder in args.eyes}
    if args.json:
        print(json.dumps(dict(note=NOTE, regions_x0_x1_y0_y1_limit_m=REGIONS, runs=runs), indent=2))
        return
    print(NOTE)
    for folder, run in runs.items():
        print(f"\n{folder}\nphase            region        limit    before     after   added pp    added pixels")
        for phase, rows in run.items():
            for name, row in rows.items():
                print(f"{phase:16} {name:13} <{REGIONS[name][-1]:3} m "
                      f"{row['before_pct']:8.2f}% {row['after_pct']:8.2f}% "
                      f"{row['added_pp']:9.2f} {row['added']:9}/{row['pixels']}")


if __name__ == "__main__":
    main()
