"""UI-44. Check for a missing HUD during the latest player launch.

    python -B tools/HudDelivery.py <add-on directory or logs in time order>

Only ordinary counts leave the parser. No images or interactive access.
A ready atlas is evidence of delivery to the compositor, not of legible icons.
The first report can precede the first asynchronous read. Absence of progress
is meaningful only with a baseline and further UI events in the same interval.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
from RecoveryReport import LOG, START, records

LEGACY = re.compile(
    r"True VR interface\. HUD \d+, UI (\d+), submitted (\d+), masks \d+, "
    r"ready (\d+), rejected (\d+), frames with labels \d+, .+")
LEGACY_WINDOW = re.compile(
    r"HUD controls\. Completed windows (\d+), missed (\d+)\. Globes \d+, .+")
DELIVERY = re.compile(
    r"HUD delivery\. UI (\d+), submitted (\d+), ready (\d+), rejected (\d+)\. "
    r"Direct (\d+), compared (\d+), original (\d+), missed (\d+)\. "
    r"Missing (\d+), device (\d+), size (\d+), format (\d+), copy (\d+), expired (\d+)\. "
    r"Separate (\d+), reordered (\d+), last formats (\d+)/(\d+)\.")
FIELDS = ("ui", "submitted", "ready", "rejected", "direct", "compared", "original", "missed",
          "missing", "device", "size", "format", "copy", "expired", "separate", "reordered",
          "gameFormat", "displayFormat")


def analyze(lines):
    version = ""
    points, legacy = [], []
    invalid = 0
    for line in lines:
        row = LOG.fullmatch(line.strip())
        if not row:
            continue
        msg = row[2]
        if launch := START.fullmatch(msg):
            version = launch[1]
            points, legacy = [], []
            invalid = 0
        elif not version:
            continue
        elif match := DELIVERY.fullmatch(msg):
            point = dict(zip(FIELDS, map(int, match.groups())))
            if (point["direct"] + point["compared"] + point["original"] != point["submitted"]
                    or point["expired"] > point["missed"]):
                invalid += 1
                continue
            points.append(point)
        elif msg.startswith("HUD delivery."):
            invalid += 1
        elif match := LEGACY.fullmatch(msg):
            legacy.append(dict(zip(FIELDS, map(int, match.groups()))))
        elif (match := LEGACY_WINDOW.fullmatch(msg)) and legacy and "missed" not in legacy[-1]:
            legacy[-1].update(complete=int(match[1]), missed=int(match[2]))
    # Current versions also emit legacy detail on some modes. Never add
    # those counters to the all-mode series or match across reports.
    modern = bool(points or invalid)
    if not modern:
        points = legacy
    stalls, late_loss = [], []
    previous = None
    resets = active = healthy = 0
    for i, point in enumerate(points):
        if point["submitted"] > point["ui"] or point["ready"] + point["rejected"] > point["submitted"]:
            invalid += 1
            previous = None
            continue
        if previous is not None:
            shared = (previous.keys() & point.keys()) - {"gameFormat", "displayFormat"}
            delta = {k: point[k] - previous[k] for k in shared}
            if min(delta.values()) < 0:
                resets += 1
            elif delta["ui"] > 0:
                active += 1
                # A few immediate frames can mask a totally broken
                # completion path. A valid original HUD is a recovery,
                # and an expired world is intentionally abandoned.
                usable = delta.get("complete", 0) + delta.get("compared", 0) + delta.get("original", 0)
                if not usable and delta.get("missed", 0) > delta.get("expired", 0):
                    late_loss.append(i+1)
                if not delta["submitted"] or not delta["ready"]:
                    stalls.append(dict(report=i+1, **delta))
                else:
                    healthy += 1
        previous = point
    return dict(version=version, source="delivery" if modern else "legacy",
                reports=len(points), resets=resets, invalid=invalid, activeWindows=active,
                progressingWindows=healthy, stalled=stalls, lateLoss=late_loss, latest=previous)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", nargs="+", type=Path)
    report = analyze(records(cli.parse_args().logs))
    print(json.dumps(report, indent=2, sort_keys=True))
    if report["invalid"] or report["stalled"] or report["lateLoss"]:
        raise SystemExit(1)
    if not report["activeWindows"]:
        raise SystemExit(2)
