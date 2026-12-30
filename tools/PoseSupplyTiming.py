"""Diagnose visible packet selection and estimate room for an extra player update.

Uses only immutable per-pair observations from the 60% motion host. No
extra render is issued. "Room" is an optimistic upper bound for the
serial worker. The repeat's submit timestamp is later than acquisition
and is used only as an upper bound. Missed intermediate work, contention,
bandwidth, visibility and simultaneous effects can reduce that room.
"""
from argparse import ArgumentParser
from collections import Counter
from itertools import groupby
from pathlib import Path
from statistics import median

from MotionTiming import read

CAUSE = ("absent", "no link", "unselected", "no cb", "no input", "no verified layout",
         "short input", "budget", "supplied", "missing sibling", "no remap")
PRIOR = ("none", "base", "update", "boundary", "early")
RELATION = ("none", "same", "newer", "older")


def analyze(frames, start=10., end=26., period=12.5):
    if not start < end or period <= 0:
        raise ValueError("Bad capture interval")
    window = [f for f in frames if start <= f["s"] < end]
    if not window or not all(f["projected"] and not f["failed"] and f.get("adTick", 0) > 0 for f in window):
        raise ValueError("Need an uninterrupted actor capture")
    counts, misses, joints = Counter(), Counter(), Counter()
    room = []
    groups = [list(group) for _, group in groupby(window, key=lambda f:f["adTick"])]
    for index, group in enumerate(groups):
        f = group[0]
        if not 0 < f.get("adBegan", 0) <= f["adIssued"] <= f["adCompleted"] <= f["submit"] + .005:
            raise ValueError("Need ordered serial completion timestamps")
        if any(r["adPose"] != f["adPose"] or r["adForward"] != f["adForward"] for r in group):
            raise ValueError("Pair mutated after publication")
        if not 0 <= f["adStream"] <= f["adOutside"] <= f["adActual"] <= f["adPlayer1"]:
            raise ValueError("Inconsistent actor changes")
        if not f["adPose"]-.002 <= f["adForward"] <= f["adSample"]+.002:
            raise ValueError("Unconfirmed preview")
        counts["pairs"] += 1
        for kind in ("Raw", "Held", "Live", "Split", "Mixed"):
            counts[kind] += bool(f["adCloth"+kind])
        counts["playerSplit"] += bool(f["adPlayerSplit"])
        if f["adUseBase"] > f["adCompleteBase"]:
            raise ValueError("Selected a nonexistent replacement")
        counts["completeBase"] += bool(f["adCompleteBase"])
        counts["useBase"] += bool(f["adUseBase"])
        if f["adStreamGap"]:
            misses[("player" if f["adStreamGap"]==2 else "other",
                    PRIOR[int(f["adBefore"])], RELATION[int(f["adRelation"])],
                    CAUSE[int(f["adBaseCause"])], CAUSE[int(f["adSiblingCause"])])] += 1
        if f["adBeyond"]:
            joints[("stream" if f["adBeyond"]==2 else "palette", int(f["adBoneRow"]),
                    int(f["adBoneN"]), int(f["adPriorRow"]), int(f["adPriorN"]))] += 1
        if index+1 >= len(groups):
            continue
        nxt = groups[index+1][0]
        if nxt["adTick"] <= f["adTick"]:
            raise ValueError("Pair clock reversed")
        if (not f["fresh"] or len(group)<2 or
                not .5*period < group[1]["predict"]-f["predict"] < 1.5*period):
            continue
        counts["repeated"] += 1
        if not f["adActual"] or f["adForward"] <= f["adPose"]+.002:
            continue
        counts["actor"] += 1
        if nxt["adPose"] < f["adForward"]-.002:
            counts["rewind"] += 1
            continue
        if not f["adOutside"]:
            counts["clipOnly"] += 1
            continue
        counts["candidate"] += 1
        # Extra work cannot delay the next normal pair. A hidden or
        # discarded parent between these observations would tighten this.
        ms = max(0., min(nxt["adBegan"], group[1]["submit"])-f["adCompleted"])
        room.append(ms)
        for threshold in (1, 3.03, 5, 7, 10):
            counts[f"room{threshold}"] += ms >= threshold
    return counts, misses, joints, room


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--hz", type=float, default=80.)
    args = parser.parse_args()
    if not 10 <= args.hz <= 240:
        parser.error("Use the refresh rate from the capture")
    combined, misses, joints = Counter(), Counter(), Counter()
    room = []
    for file in args.paths:
        counts, why, bones, samples = analyze(read(file), period=1000/args.hz)
        combined.update(counts)
        misses.update(why)
        joints.update(bones)
        room.extend(samples)
    print(dict(combined))
    print("Missing previous stream by owner, packet, relation, reason and missing sibling")
    for case, n in misses.most_common(12):
        print(n, *case)
    print("First refused landmarks by type, row/count and prior row/count")
    for case, n in joints.most_common(8):
        print(n, *case)
    print("Median room (ms)", round(median(room), 2) if room else "none")
