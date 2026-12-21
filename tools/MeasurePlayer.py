"""Summarize player timing from ordinary local GW2 VR Nexus log lines.
No screenshots, character names, account data or other log messages are exported.
"""
import argparse
import json
import math
import re
from pathlib import Path


WINDOW = re.compile(
    r"Stereo window (\d+)\. Intervals (\d+), fresh (\d+), period [^,]+, "
    r"changes \d+, elapsed ([\d.]+) ms,")
ACTOR = re.compile(
    r"Actor (\d+)\. Pairs (\d+)\. Near draws / fresh (\d+)/(\d+)\. "
    r"Joined pairs (\d+)\. Parts / streamed / animated / retained (\d+)/(\d+)/(\d+)/(\d+)\. "
    r"Changes / backward / mixed / eye mismatch (\d+)/(\d+)/(\d+)/(\d+)\. Oldest (\d+) ms\.")
KEYS = ("serial", "pairs", "near", "fresh", "joined", "parts", "streamed", "animated",
        "retained", "changes", "backward", "mixed", "eye_mismatch", "oldest_ms")


def windows(lines):
    pending = None
    for number, raw in enumerate(lines, 1):
        if "[GW2 VR]" not in raw or "[INFO]" not in raw:
            continue
        text = raw.split("[INFO]", 1)[1].strip()
        if text.startswith("Stereo window "):
            pending = None
            m = WINDOW.match(text)
            if m:
                i, pairs, complete, ms = m.groups()
                pending = int(i), int(pairs), int(complete), float(ms)
            continue
        m = ACTOR.fullmatch(text)
        if not m or pending is None:
            continue
        serial, intervals, scenes, ms = pending
        pending = None
        d = dict(zip(KEYS, map(int, m.groups())))
        if d["serial"] != serial:
            continue
        if (not (math.isfinite(ms) and ms > 0 and 0 < d["pairs"] <= intervals + 1)
                or scenes > intervals + 1 or d["fresh"] > d["near"]
                or not d["backward"] <= d["changes"] <= d["joined"] <= d["pairs"]
                or d["mixed"] > d["joined"] or d["eye_mismatch"] > d["pairs"]
                or not d["retained"] <= d["animated"] <= d["parts"] <= d["near"]
                or not d["joined"] <= d["streamed"] <= d["parts"] - d["joined"]
                or (d["parts"] and not d["joined"])):
            raise ValueError(f"Inconsistent GW2 VR counters at line {number}")
        yield dict(d, intervals=intervals, scenes=scenes, elapsed_ms=ms)


def summarize(rows):
    if not rows:
        return {"windows": 0, "status": "No complete paired GW2 VR actor and stereo reports"}
    totals = {k: sum(row[k] for row in rows) for k in (*KEYS[1:-1], "intervals", "scenes")}
    ms = math.fsum(row["elapsed_ms"] for row in rows)
    joined = totals["joined"]
    rates = {k: round(totals[k] * 1000 / ms, 2) for k in ("intervals", "scenes", "changes")}
    return dict(windows=len(rows), elapsed_ms=round(ms, 2), totals=totals,
                stereo_pairs_per_s=rates["intervals"], full_scenes_per_s=rates["scenes"],
                joined_coverage=round(joined / totals["pairs"], 4),
                observed_pose_changes_per_s=rates["changes"] if joined else None,
                oldest_ms=max(r["oldest_ms"] for r in rows) if joined else None,
                suspect_windows=[i for i, r in enumerate(rows, 1)
                                 if r["mixed"] or r["eye_mismatch"] or r["backward"]])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--windows", action="store_true", help="Include per-window counts")
    args = parser.parse_args()
    with args.log.open(encoding="utf-8-sig", errors="replace") as file:
        rows = list(windows(file))
    result = summarize(rows)
    if args.windows:
        result["measurements"] = rows
    print(json.dumps(result, indent=2, allow_nan=False))
