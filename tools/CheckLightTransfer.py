"""Compare independent --study-light replays against two desktop views.

Use two captures in the same area. Each original eye is evaluated against
its own desktop and against the desktop at the other pose. The latter
reveals some surfaces the first camera did not see. A cross-view colour
difference is a diagnostic, since time and viewing angle also changed.
"""
import argparse
import json
from pathlib import Path
import re

import numpy as np

from CompareMotion import Frame
from CompareWorld import change_camera, count, magnitude, record_error


def sample(current, witness, columns):
    p, y, x = current.sample(columns)
    other = change_camera(p, current.c, witness.c)
    a, here = current.source(p)
    b, there = witness.source(other)
    # Never score the wrong surface if a replay changed the depth winner.
    # Check the whole depth target, including unsampled fine detail.
    first = next(iter(current.runs.values()))[1]
    if not all(np.array_equal(first, d) for _, d in current.runs.values()):
        raise ValueError("Depth changed across lighting replays")
    native = abs(first[y, x]-current.nz[y, x]) < .0075*current.nz[y, x]
    # For the more restrictive subset also require matching geometry and
    # native (pre-lighting) material at the other eye pose.
    paired, py, px, _, _ = witness.paired(other)
    same = paired & (magnitude(current.eye[y, x], witness.eye[py, px]) <= 12)
    revealed = native & a["outside"] & ~a["behind"] & b["lit"]
    groups = dict(direct=(native & a["lit"], here), revealed=(revealed, there),
                  matched=(revealed & same, there),
                  beyond_edge=(revealed & ~a["edge"], there))
    previous = next(iter(witness.runs.values()))[1]
    anchored = same & native & (abs(previous[py, px]-witness.nz[py, px]) < .0075*witness.nz[py, px])
    # A repeated native material can still change in the world, especially
    # a shadow or a spell. Report these separately from desktop errors.
    motion = dict(covered=anchored & a["lit"] & b["lit"] & (magnitude(here, there) <= 8),
                  outside=anchored & a["outside"] & b["outside"] & ~a["behind"] & ~b["behind"],
                  crossing=anchored & ((a["outside"] & b["lit"]) | (a["lit"] & b["outside"])))
    result = {}
    for tag, (colour, _) in current.runs.items():
        out = dict(samples=len(x), depth_rejected=count(~native))
        for name, (valid, target) in groups.items():
            error = magnitude(colour[y[valid], x[valid]], target[valid])
            record_error(out, name+"_", error)
            out[name+"_mean"] = round(float(error.mean()), 4) if len(error) else None
        delta = magnitude(colour[y, x], witness.runs[tag][0][py, px])
        for name, valid in motion.items():
            record_error(out, "motion_"+name+"_", delta[valid])
        result[tag] = out
    return result


def study(folder, products, poses, tags, columns=384):
    if len(tags) < 2 or len(tags) != len(set(tags)) or not all(re.fullmatch(r'[A-Za-z0-9_]+', t) for t in tags):
        raise ValueError("Choose at least two distinct replay tags")
    if len(set(poses)) != 2 or len(poses) != 2 or not all(0 <= i <= 99 for i in poses):
        raise ValueError("Choose two different poses")
    if not 16 <= columns <= 1024:
        raise ValueError("Invalid grid size")
    frames = [Frame(dict(input=folder, pose=i, id=""), products, tags, lighting=True) for i in poses]
    for f in frames:
        if (min(f.h, f.w) < 8 or f.world.shape != f.before.shape or len(f.e) < 21 or
                (f.dw, f.dh) != tuple(f.e[3:5]) or min(f.e[5:8]) <= 0 or
                abs(np.linalg.norm(f.e[10:14])-1) > .002 or f.e[17] >= f.e[18] or
                f.e[19] >= f.e[20] or not f.time):
            raise ValueError("Invalid camera or image dimensions")
    a, b = frames
    if a.time >= b.time or a.e[2] >= b.e[2]:
        raise ValueError("Use captures in chronological order")
    return dict(columns=columns, poses=poses, interval_ms=int(b.time-a.time),
                earlier=sample(a, b, columns), later=sample(b, a, columns))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path)
    ap.add_argument("products", type=Path)
    ap.add_argument("--poses", type=int, nargs=2, required=True)
    ap.add_argument("--tags", nargs="+", required=True)
    ap.add_argument("--columns", type=int, default=384)
    args = ap.parse_args()
    print(json.dumps(study(**vars(args)), indent=2))
