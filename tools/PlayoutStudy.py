"""Replay a single player clock between two confirmed actor samples.

Pass one or more actor-enabled pace files from the same experimental arm.
An elapsed worker interval drives the clock. Only scoring uses first display
prediction. Repeated displays of a worker pair never move the actor.

The two approval masks bracket an unknown in these recordings. 'submitted'
uses the intersection of both eyes' submitted live rows, known after drawing.
'members' also requires every classified player member to have joined.
Neither can establish slot identity, which hidden or held parts belong to
the player, or native endpoint compatibility under different blend weights.
Real use needs a preflight over both eyes and all moving attachments.
The model never constructs vertices, supplies missing rows or grants a link.
"""
import argparse
import csv
import math
import sys
from dataclasses import dataclass
from pathlib import Path
from statistics import fmean

from MotionTiming import percentile, read


EPS = .002  # reported clock precision in ms
FIELDS = ("scene", "adTick", "adTime", "adPublication", "adSample", "adPose",
          "adShadow", "adAction", "adSliding", "adStopped", "adPlayerSplit",
          "adMembers", "adRendered", "adBound", "adGlides", "adJoined")


@dataclass(frozen=True)
class Bracket:
    """One coefficient for all verified rows, including cloth, hands and feet."""
    older: float
    newer: float
    time: float

    @property
    def weight(self):
        if self.older == self.newer:
            return 1.
        return (self.time - self.older) / (self.newer - self.older)


class Clock:
    def __init__(self):
        self.last = self.scene = self.origin = self.pick = None

    def step(self, now, sample, scene, adopted, whole):
        """Call after packet admission and the native compatibility checks.

        An incoming sample replaces the older endpoint. The scalar clock can
        carry over, but the previous synthetic pose is never a geometry source.
        Keep the same bracket for a verified same-instant renumber or repeat.
        Lost links, a stop, or stale timing force the whole body to the goal.
        """
        if not 0 < sample <= now or not math.isfinite(now):
            raise ValueError("Invalid playout timestamp")
        prev = self.pick
        if prev and (sample < prev.newer or now <= self.last):
            raise ValueError("Reset clock across a discontinuity")
        low = time = sample
        origin = scene
        if prev and whole and 1 < now-self.last <= 66 and now-sample <= 120:
            # These are reuse limits only. The native 260 ms endpoint guard
            # and the stricter view, age, ownership and scene proofs still apply.
            if adopted and 0 < sample-prev.newer < 260:
                low, origin = prev.newer, self.scene
            elif not adopted and sample == prev.newer:
                low, origin = prev.older, self.origin
            if self.scene <= scene <= origin + 1 and low < sample:
                # Follow elapsed worker time. Divide a large backlog over at
                # most two ordinary steps if a new endpoint replaces this one.
                # Waiting longer would force the full deficit onto that step.
                elapsed = now-self.last
                time = min(sample, max(low, prev.time + elapsed, (prev.time + sample)*.5))
            else:
                low, origin = sample, scene
        self.last, self.scene, self.origin = now, scene, origin
        self.pick = Bracket(low, sample, time)
        return self.pick


def distinct(rows, start=10., end=26.):
    """Read each pair on its first display. Don't bridge a missed recording."""
    pairs = []
    if not start < end:
        raise ValueError("Invalid study window")
    for row in rows:
        if not start <= row["s"] < end:
            continue
        if (not row["projected"] or row["failed"] or not row["geometry"] or not row["thread"]
                or not all(math.isfinite(row.get(k, math.nan)) for k in FIELDS + ("predict",))
                or row["adTick"] <= 0):
            raise ValueError("Need an uninterrupted actor recording")
        if pairs:
            last = pairs[-1]
            if row["adTick"] == last["adTick"]:
                if any(row[k] != last[k] for k in FIELDS):
                    raise ValueError("Repeated display changed the actor")
                continue
            if (row["adTick"] < last["adTick"] or row["adSample"] < last["adSample"]
                    or not 1 < row["adTime"]-last["adTime"] <= 66
                    or not 0 < row["predict"]-last["predict"] <= 100):
                raise ValueError("Discontinuous pair timeline")
        if (not 0 < row["adSample"] <= row["adPublication"] <= row["adTime"]
                or not all(0 < row[k] <= row["adSample"] + EPS for k in ("adPose", "adShadow"))):
            raise ValueError("Unconfirmed sample or clock")
        if not (0 <= row["adJoined"] <= row["adGlides"] <= row["adMembers"]
                and row["adJoined"] <= row["adRendered"] <= min(row["adMembers"], row["adBound"])
                and row["adAction"] in (0, 1, 2, 3)
                and row["adSliding"] in (0, 1) and row["adStopped"] in (0, 1)
                and (row["adSliding"] or not row["adJoined"])):
            raise ValueError("Inconsistent player counts")
        pairs.append(row)
    if len(pairs) < 2:
        raise ValueError("Too few distinct pairs")
    return pairs


def replay(pairs, mode):
    if mode not in ("members", "submitted"):
        raise ValueError("Unknown approval mask")
    clock = Clock()
    for r in pairs:
        whole = (r["adSliding"] and not r["adStopped"] and not r["adPlayerSplit"]
                 and 0 < r["adJoined"] == r["adRendered"]
                 and (mode == "submitted" or r["adJoined"] == r["adMembers"]))
        yield clock.step(r["adTime"], r["adSample"], r["scene"], r["adAction"] == 1, whole)


def summarize(takes):
    """Pool squared errors over actual transitions, never across take edges.

    The floor counts only steps fixed at both ends by an approval mask.
    It assumes zero error on all remaining steps and is not achievable in
    general. The mean and p95 ages use the worker's clock at pose selection.
    """
    for mode in ("recorded", "arrival", "newest", "members", "submitted"):
        errors, ages, steps, speeds = [], [], [], []
        fixed = []
        below = partial = 0
        key = {"recorded": "adPose", "arrival": "adShadow", "newest": "adSample"}.get(mode)
        for pairs in takes:
            brackets = None if key else list(replay(pairs, mode))
            times = [r[key] for r in pairs] if key else [b.time for b in brackets]
            for r, t in zip(pairs, times):
                ages.append(r["adTime"] - t)
                below += t < r["adSample"] - EPS
                partial += 0 < r["adJoined"] < r["adRendered"]
            for i, (a, b, x, y) in enumerate(zip(pairs, pairs[1:], times, times[1:])):
                steps.append(y-x)
                speeds.append((y-x)/(b["adTime"]-a["adTime"]))
                errors.append(abs((y-x)-(b["predict"]-a["predict"])))
                if brackets and all(u.older == u.newer for u in brackets[i:i+2]):
                    fixed.append(errors[-1])
        yield dict(clock=mode, pairs=len(ages), transitions=len(errors), observedPartial=partial,
                   behindGoal=below, reversed=sum(t < -EPS for t in steps),
                   still=sum(abs(v) < .05 for v in speeds), fast=sum(v > 1.5 for v in speeds),
                   ageMeanMs=round(fmean(ages), 2), age95Ms=round(percentile(ages, .95), 2),
                   error95Ms=round(percentile(errors, .95), 2), maxErrorMs=round(max(errors), 2),
                   fixedSteps=len(fixed) if not key else None,
                   floorMs=round(math.sqrt(sum(e*e for e in fixed)/len(errors)), 3) if not key else None,
                   rmsMs=round(math.sqrt(fmean(e*e for e in errors)), 3))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10.)
    parser.add_argument("--end", type=float, default=26.)
    parser.add_argument("--pooled-only", action="store_true")
    args = parser.parse_args()
    seen, writer, group = set(), None, []
    for path in args.files:
        if path.resolve() in seen:
            parser.error("Duplicate input file")
        seen.add(path.resolve())
        group.append(distinct(read(path), args.start, args.end))
    reports = [] if args.pooled_only else [(p.stem, [g]) for p, g in zip(args.files, group)]
    for name, takes in reports + [("pooled", group)]:
        for entry in summarize(takes):
            result = dict(take=name, **entry)
            if writer is None:
                writer = csv.DictWriter(sys.stdout, fieldnames=list(result), lineterminator="\n")
                writer.writeheader()
            writer.writerow(result)
