"""TD-07. Compare adjacent True Depth counters without copying private log text.

Pass the add-on folder or oldest-to-newest logs. No input, recording, or
driver access. A drag is observed at completion and may span intervals.
An interval without a completion need not be a stationary interval.
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

from RecoveryReport import LOG, START, records
from PlaytestTiming import DELIVERY, STOP

TOTAL = re.compile(
    r"True Depth totals at (\d+) ms\. Views (\d+), both eyes supplied (\d+), "
    r"distinct center sources (\d+), source age sum (\d+) ms\.")
TURN = re.compile(
    r"True Depth turns at (\d+) ms\. Kept (\d+), bounded (\d+)\. "
    r"Missing source (\d+), seat (\d+), placement (\d+), binding (\d+)\.")
PATH = re.compile(
    r"True Depth path at (\d+) ms\. Kept clock (\d+), gap (\d+), arm (\d+)\. "
    r"Lost geometry (\d+), source (\d+), clock (\d+), gap (\d+), pivot (\d+), arm (\d+), room (\d+)\.")
PATH_FIELDS = ("sweepClock", "sweepGap", "sweepArm", "geometry", "origin", "clock", "gap", "pivot", "arm", "room")
STATE = re.compile(r"Render state (fixed|orbit), selected True Depth( Fixed)?, paused 0\. ")
CATEGORIES = ("kept", "bounded", "noSource", "seat", "placement", "binding")


def interval(old, new, left, right):
    """Form an identity-checked difference. No interpolation across gaps."""
    if len(old) != len(new) or old[0] != new[0] or old[0] not in ("Fixed", "Orbit"):
        return None
    base, end = old[1], new[1]
    if len(base) != len(end) or len(end) not in (5, 11, 21):
        return None
    delta = [y - x for x, y in zip(base, end)]
    ms, views, paired, sources, age = delta[:5]
    if min(delta) < 0 or not (8000 <= ms <= 12000 and 0 < views and sources <= paired <= views):
        return None
    if old[2] != new[2] or new[3] - old[3] != views:
        return None
    row = dict(mode=old[0], worker=bool(old[2]), ms=ms, views=views, both=paired,
               distinct=sources, misses=views-paired, leftEnded=left, rightEnded=right,
               suppliedSourceAgeMs=round(age/paired, 3) if paired else None)
    if len(delta) >= 11:
        row.update(zip(CATEGORIES, delta[5:11]))
        if sum(delta[7:11]) != views-paired or max(delta[5:7]) > paired:
            return None
    if len(delta) == 21:
        row.update(zip(PATH_FIELDS, delta[11:]))
        if sum(delta[14:]) != row["placement"] or sum(delta[11:14]) > paired:
            return None
    return row


def analyze(lines):
    """Return only the latest launch. A truncated opening is not a baseline."""
    rows = []
    version = mode = ""
    detailed = path = False
    old = pending = world = None
    right = left = rejected = 0
    for line in lines:
        record = LOG.fullmatch(line.strip())
        if not record:
            continue
        msg = record[2]
        opened = START.fullmatch(msg)
        if opened:
            version = opened[1]
            detailed = tuple(map(int, version.split("."))) >= (0, 9, 51, 41)
            path = tuple(map(int, version.split("."))) >= (0, 9, 51, 42)
            rows = []
            right = left = rejected = 0
            mode = ""
            old = pending = world = None
            continue
        if not version:
            continue
        if msg.startswith(("Render state ", "Game phase ", "Guild Wars 2 is in the background.",
                           "Focus returned after ", "OpenXR stereo active", "The game closed", *STOP)):
            old = pending = world = None
            left = right = 0
            if msg.startswith("Render state "):
                state = STATE.match(msg)
                mode = ("Fixed" if state[2] else "Orbit") if state else ""
            continue
        if not mode:
            continue
        left += int(msg.startswith("Left-drag camera pitch "))
        right += int(msg.startswith("Right-drag camera pitch "))
        delivery = DELIVERY.fullmatch(msg)
        if delivery:
            if pending:
                old = pending = None
                left = right = 0
                rejected += 1
            world = (int(delivery[1]), int(delivery[9]), int(delivery[2]))
            continue
        if not msg.startswith(("True Depth totals at ", "True Depth turns at ", "True Depth path at ")):
            continue
        total, reason = TOTAL.fullmatch(msg), TURN.fullmatch(msg)
        if total and world and int(total[1]) == world[0] and pending is None:
            pending = tuple(map(int, total.groups()))
            if detailed:
                continue
        elif reason and detailed and pending and len(pending)==5 and int(reason[1]) == pending[0]:
            pending += tuple(map(int, reason.groups()[1:]))
            if path:
                continue
        elif path and pending and len(pending)==11 and (extra:=PATH.fullmatch(msg)) and int(extra[1])==pending[0]:
            pending += tuple(map(int, extra.groups()[1:]))
        else:
            old = pending = world = None
            rejected += 1
            left = right = 0
            continue
        current = (mode, pending, world[1], world[2])
        world = None
        valid = pending[3] <= pending[2] <= pending[1]
        if detailed:
            valid &= max(pending[5:7]) <= pending[2] and sum(pending[7:11]) == pending[1]-pending[2]
        if path:
            valid &= sum(pending[14:]) == pending[9] and sum(pending[11:14]) <= pending[2]
        pending = None
        if not valid:
            rejected += 1
            old = None
        else:
            if old:
                row = interval(old, current, left, right)
                if row:
                    rows.append(row)
                else:
                    rejected += 1
            old = current
        left = right = 0
    return dict(version=version, reasons=detailed, windows=rows, rejected=rejected,
                incomplete=bool(pending))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        report = analyze(records(args.paths))
    except OSError:
        parser.error("Could not read this log selection")
    print(json.dumps(report, ensure_ascii=True, allow_nan=False))
