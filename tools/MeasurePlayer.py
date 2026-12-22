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
CADENCE = re.compile(
    r"Player cadence (\d+)\. Continuous intervals / changes (\d+)/(\d+)\. "
    r"Holds reaching 100 / 200 ms (\d+)/(\d+)\. Longest ([\d.]+) ms\. "
    r"Early builds (\d+), peak launch ([\d.]+) ms\.")
CADENCE_KEYS = ("continuous", "advances", "holds_100", "holds_200", "longest_ms",
                "early_builds", "peak_launch_ms")
ACTOR = re.compile(
    r"Actor (\d+)\. Pairs (\d+)\. Near draws / fresh (\d+)/(\d+)\. "
    r"Joined pairs (\d+)\. Parts / streamed / animated / retained (\d+)/(\d+)/(\d+)/(\d+)\. "
    r"Changes / backward / mixed / eye mismatch (\d+)/(\d+)/(\d+)/(\d+)\. Oldest (\d+) ms\."
    r"(?: Repair tags / updates L (\d+)/(\d+) R (\d+)/(\d+)\.)?")
KEYS = ("serial", "pairs", "near", "fresh", "joined", "parts", "streamed", "animated",
        "retained", "changes", "backward", "mixed", "eye_mismatch", "oldest_ms")
REPAIR = ("left_tagged", "left_updates", "right_tagged", "right_updates")
INPUTS = re.compile(
    r"Geometry inputs (\d+)\. Missing layouts (\d+)\. Ordinary placement / missing stream / "
    r"varying stream / placed (\d+)/(\d+)/(\d+)/(\d+)\. Position textures requested / staged / ready "
    r"/ over budget (\d+)/(\d+)/(\d+)/(\d+), (\d+) KiB\. Placement / position draws "
    r"L (\d+)/(\d+) R (\d+)/(\d+)\.(?: Split vertex draws staged (\d+) L (\d+) R (\d+)\.)?")
INPUT_KEYS = ("missing_layouts", "ordinary", "unbound", "varying", "placed",
              "position_requests", "position_staged", "position_ready", "position_over_budget",
              "position_kib", "left_placed", "left_position", "right_placed", "right_position",
              "split_staged", "left_split", "right_split")
READBACK = re.compile(
    r"GPU readback (\d+)\. Deferred vertex / pixel / depth / mesh / texture (\d+)/(\d+)/(\d+)/(\d+)/(\d+)\. "
    r"Recovered poses shown (\d+)\.")
BUSY_KEYS = ("deferred_vertex", "deferred_pixel", "deferred_depth", "deferred_mesh",
             "deferred_texture", "recovered_poses")


def windows(lines):
    pending = None
    for number, raw in enumerate(lines, 1):
        if "[GW2 VR]" not in raw or "[INFO]" not in raw:
            continue
        text = raw.split("[INFO]", 1)[1].strip()
        if text.startswith("Stereo window "):
            pending = None
            evidence = {}
            m = WINDOW.match(text)
            if m:
                i, pairs, complete, ms = m.groups()
                pending = int(i), int(pairs), int(complete), float(ms)
            continue
        if pending is None:
            continue
        if text.startswith("Player cadence "):
            m = CADENCE.fullmatch(text)
            if m and int(m[1]) == pending[0] and "continuous" not in evidence:
                c = dict(zip(CADENCE_KEYS, (int(m[2]), int(m[3]), int(m[4]), int(m[5]),
                                             float(m[6]), int(m[7]), float(m[8]))))
                # A hold can reach 100 ms just before a reporting boundary
                # and 200 ms just after. Count each crossing independently.
                if not (max(c["advances"], c["holds_100"], c["holds_200"]) <=
                        c["continuous"] <= pending[1] and c["early_builds"] <= pending[1] and
                        math.isfinite(c["longest_ms"]) and math.isfinite(c["peak_launch_ms"])):
                    raise ValueError(f"Inconsistent player timing at line {number}")
                evidence.update(c)
            continue
        if text.startswith(("Geometry inputs ", "GPU readback ")):
            # The game emits these only in windows with relevant events.
            # Older builds have no such counters. Never infer a zero from
            # a missing line or join records from two different windows.
            m = INPUTS.fullmatch(text)
            keys = INPUT_KEYS
            if not m:
                m = READBACK.fullmatch(text)
                keys = BUSY_KEYS
            if m and int(m[1]) == pending[0] and keys[0] not in evidence:
                evidence.update((k, int(v)) for k, v in zip(keys, m.groups()[1:]) if v is not None)
            continue
        m = ACTOR.fullmatch(text)
        if not m:
            continue
        serial, intervals, scenes, ms = pending
        pending = None
        values = m.groups()
        d = dict(zip(KEYS, map(int, values[:len(KEYS)])))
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
        if values[-1] is not None:
            d.update(zip(REPAIR, map(int, values[len(KEYS):])))
            if d["left_tagged"] > d["left_updates"] or d["right_tagged"] > d["right_updates"]:
                raise ValueError(f"Inconsistent GW2 VR repair counters at line {number}")
        yield dict(d, intervals=intervals, scenes=scenes, elapsed_ms=ms, **evidence)


def summarize(rows):
    if not rows:
        return {"windows": 0, "status": "No complete paired GW2 VR actor and stereo reports"}
    totals = {k: sum(row[k] for row in rows) for k in (*KEYS[1:-1], "intervals", "scenes")}
    ms = math.fsum(row["elapsed_ms"] for row in rows)
    joined = totals["joined"]
    rates = {k: round(totals[k] * 1000 / ms, 2) for k in ("intervals", "scenes", "changes")}
    measured = [r for r in rows if REPAIR[0] in r]
    repair = {k: sum(r[k] for r in measured) for k in REPAIR}
    repair["windows"] = len(measured)
    for eye in ("left", "right"):
        count = repair[eye + "_updates"]
        repair[eye + "_fraction"] = repair[eye + "_tagged"] / count if count else None
    inputs = {}
    for group, keys in (("geometry", INPUT_KEYS[:-3]), ("split", INPUT_KEYS[-3:]), ("readback", BUSY_KEYS)):
        observed = [r for r in rows if keys[0] in r]
        if observed:
            inputs[group] = dict(reporting_windows=len(observed),
                                 **{key: sum(r[key] for r in observed) for key in keys})
    measured = [r for r in rows if "continuous" in r]
    cadence = {}
    if measured:
        cadence = {k: sum(r[k] for r in measured)
                   for k in ("continuous", "advances", "holds_100", "holds_200", "early_builds")}
        cadence["windows"] = len(measured)
        cadence["longest_ms"] = max((r["longest_ms"] for r in measured if r["continuous"]), default=None)
        cadence["peak_launch_ms"] = max((r["peak_launch_ms"] for r in measured if r["early_builds"]), default=None)
    return dict(windows=len(rows), cadence=cadence, elapsed_ms=round(ms, 2), totals=totals,
                stereo_pairs_per_s=rates["intervals"], full_scenes_per_s=rates["scenes"],
                joined_coverage=round(joined / totals["pairs"], 4),
                observed_pose_changes_per_s=rates["changes"] if joined else None,
                oldest_ms=max(r["oldest_ms"] for r in rows) if joined else None,
                repair=repair, inputs=inputs,
                suspect_windows=[i for i, r in enumerate(rows, 1)
                                 if r["mixed"] or r["eye_mismatch"] or r["backward"] or
                                 any(r.get(eye+"_tagged") != r.get(eye+"_updates") for eye in ("left", "right")) or
                                 any(r.get("left_" + k) != r.get("right_" + k) for k in ("placed", "position", "split"))])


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
