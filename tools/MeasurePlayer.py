"""Summarize player timing from ordinary local GW2 VR Nexus log lines.
No screenshots, character names, account data or other log messages are exported.
"""
import argparse
import json
import math
import re
import statistics
from pathlib import Path

if __package__:
    from .MeasurePacing import WORK
else:
    from MeasurePacing import WORK


WINDOW = re.compile(
    r"Stereo window (\d+)\. Intervals (\d+), fresh (\d+), period [^,]+, "
    r"changes \d+, elapsed ([\d.]+) ms,")
CADENCE = re.compile(
    r"Player cadence (\d+)\. Continuous intervals / changes (\d+)/(\d+)\. "
    r"Holds reaching 100 / 200 ms (\d+)/(\d+)\. Longest ([\d.]+) ms\. "
    r"Early builds (\d+), peak launch ([\d.]+) ms\."
    r"(?: In longest hold, repeated pairs (\d+), peak pair gap ([\d.]+) ms\.)?")
CADENCE_KEYS = ("continuous", "advances", "holds_100", "holds_200", "longest_ms",
                "early_builds", "peak_launch_ms")
TARGET = re.compile(
    r"Stereo targets (\d+)\. World (\d+) x (\d+), display (\d+) x (\d+), adaptive ([01])\. "
    r"Lighting coverage ([\d.]+)%\.")
GAME_POSTS = re.compile(
    r"Game posts (\d+)\. Intervals (\d+) in ([\d.]+) ms\. Longest ([\d.]+) ms\. "
    r"Gaps reaching 100 / 200 ms (\d+)/(\d+)\.")
DELIVERY = re.compile(
    r"Pose delivery (\d+)\. Early copies (\d+), preserved player updates (\d+), "
    r"opaque camera matches (\d+), joined updates on older meshes (\d+), single late polls (\d+)\.")
DELIVERY_KEYS = ("early_copies", "preserved_player", "opaque_matches", "bridged", "single_late")
RECOVERY = re.compile(
    r"Player recovery (\d+)\. Compact (\d+), same scene beyond 240 ms (\d+), first poll after readback (\d+)\.")
RECOVERY_KEYS = ("compact", "own_span", "after_read")
TRANSFERS = re.compile(
    r"Player transfers (\d+)\. Boundary (\d+), early (\d+), live beyond ordinary table (\d+)\.")
TRANSFER_KEYS = ("boundary_pose", "early_pose", "live_pose")
GPU_QUERIES = re.compile(
    r"GPU query totals (\d+)\. Submitted (\d+), delivered (\d+), pending frequency / stamp polls (\d+)/(\d+), "
    r"disjoint / old / invalid / failed (\d+)/(\d+)/(\d+)/(\d+)\.")
QUERY_KEYS = ("submitted", "delivered", "waiting_clock", "waiting_stamp", "disjoint", "old", "invalid", "failed")
SCENERY = re.compile(
    r"Retained scenery (\d+)\. Candidate / bounded / skipped draws L (\d+)/(\d+)/(\d+) "
    r"R (\d+)/(\d+)/(\d+)\. Skipped / candidate indices L (\d+)/(\d+) R (\d+)/(\d+)\.")
SCENERY_KEYS = ("left_candidates", "left_bounded", "left_skipped",
                "right_candidates", "right_bounded", "right_skipped",
                "left_saved_indices", "left_indices", "right_saved_indices", "right_indices")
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
TRAVEL = re.compile(
    r"Travel (\d+)\. Moving / measured / aligned / step corrections / declined\. "
    r"Scenes (\d+)(?:/\d+){4}, poses (\d+)(?:/\d+){4}\. Fresh poses on older scenes \d+\. "
    r"Partial updates kept \d+ bindings\. Fractional steps / previous camera\. "
    r"Scenes \d+/\d+, poses \d+/\d+\. Withheld (\d+)\.")


def windows(lines):
    previous = None
    for row in _reports(lines):
        # Projection resumption can reprint the last completed interval
        # with a new timestamp. A new session can legitimately start at 1.
        if row["serial"] > 1 and row == previous:
            continue
        previous = row.copy()
        yield row


def _reports(lines):
    pending = None
    complete = None
    for number, raw in enumerate(lines, 1):
        if "[GW2 VR]" not in raw or "[INFO]" not in raw:
            continue
        text = raw.split("[INFO]", 1)[1].strip()
        if text.startswith("Stereo window "):
            if complete is not None:
                yield complete
                complete = None
            pending = None
            evidence = {}
            m = WINDOW.match(text)
            if m:
                i, pairs, scenes, ms = m.groups()
                pending = int(i), int(pairs), int(scenes), float(ms)
            continue
        # Travel follows Actor. Missing records can mean an older build,
        # so classify only intervals with an explicit travel measurement.
        if complete is not None and "withheld" not in complete and text.startswith("Travel "):
            m = TRAVEL.fullmatch(text)
            if m and int(m[1]) == complete["serial"]:
                complete.update(moving_scenes=int(m[2]), moving_poses=int(m[3]), withheld=int(m[4]))
            continue
        if pending is None:
            continue
        if text.startswith("Game posts "):
            m = GAME_POSTS.fullmatch(text)
            if m and int(m[1]) == pending[0] and "post_intervals" not in evidence:
                count, duration, longest = int(m[2]), float(m[3]), float(m[4])
                gaps, severe = int(m[5]), int(m[6])
                if not (0 < count and 0 < longest <= duration and math.isfinite(duration) and
                        severe <= gaps <= count and 100 * (gaps + severe) <= duration and
                        (not severe or longest >= 200) and (not gaps or longest >= 100)):
                    raise ValueError(f"Inconsistent game timing at line {number}")
                evidence.update(post_intervals=count, post_ms=duration, post_longest_ms=longest,
                                post_gaps_100=gaps, post_gaps_200=severe)
            continue
        if text.startswith("Stereo work "):
            m = WORK.match(text)
            if m and int(m[1]) == pending[0] and "gpu_samples" not in evidence:
                samples, ms, over = int(m[6]), float(m[7]), int(m[9])
                if over > samples or not math.isfinite(ms):
                    raise ValueError(f"Inconsistent GPU spans at line {number}")
                evidence.update(gpu_samples=samples, gpu_mean_ms=ms)
            continue
        if text.startswith("GPU query totals "):
            m = GPU_QUERIES.fullmatch(text)
            if m and int(m[1]) == pending[0] and "gpu_queries" not in evidence:
                counts = dict(zip(QUERY_KEYS, map(int, m.groups()[1:])))
                # Pending counters count polls. A creation error can occur
                # before the first submission and one set may be in flight.
                done = sum(counts[k] for k in ("delivered", "disjoint", "old", "invalid"))
                if not done <= counts["submitted"] <= done + counts["failed"] + 1:
                    raise ValueError(f"Inconsistent GPU query counters at line {number}")
                evidence["gpu_queries"] = counts
            continue
        if text.startswith("Stereo targets "):
            m = TARGET.fullmatch(text)
            if m and int(m[1]) == pending[0] and "target" not in evidence:
                w, h, dw, dh, adaptive = map(int, m.groups()[1:6])
                coverage = float(m[7])
                if not (0 < w <= dw and 0 < h <= dh and 0 <= coverage <= 100):
                    raise ValueError(f"Inconsistent stereo target at line {number}")
                evidence.update(target=f"{w}x{h}", display=f"{dw}x{dh}",
                                adaptive=bool(adaptive), shaded_percent=coverage)
            continue
        if text.startswith("Pose delivery "):
            m = DELIVERY.fullmatch(text)
            if m and int(m[1]) == pending[0] and "early_copies" not in evidence:
                evidence.update(zip(DELIVERY_KEYS, map(int, m.groups()[1:])))
            continue
        if text.startswith("Player recovery "):
            m = RECOVERY.fullmatch(text)
            if m and int(m[1]) == pending[0] and "compact" not in evidence:
                evidence.update(zip(RECOVERY_KEYS, map(int, m.groups()[1:])))
            continue
        if text.startswith("Player transfers "):
            m = TRANSFERS.fullmatch(text)
            if m and int(m[1]) == pending[0] and "boundary_pose" not in evidence:
                evidence.update(zip(TRANSFER_KEYS, map(int, m.groups()[1:])))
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
                if m[9] is not None:
                    repeats, gap = int(m[9]), float(m[10])
                    if not 0 <= gap <= min(c["longest_ms"], 1000.) or (not c["continuous"] and repeats):
                        raise ValueError(f"Inconsistent display interval at line {number}")
                    # A single hold can start before this window. Repeated pairs
                    # in that hold can therefore exceed this window's count.
                    c.update(repeated_pairs=repeats, pair_gap_ms=gap)
                evidence.update(c)
            continue
        if text.startswith("Retained scenery "):
            m = SCENERY.fullmatch(text)
            if m and int(m[1]) == pending[0] and SCENERY_KEYS[0] not in evidence:
                counts = dict(zip(SCENERY_KEYS, map(int, m.groups()[1:])))
                for eye in ("left_", "right_"):
                    n, bulk = counts[eye+"skipped"], counts[eye+"saved_indices"]
                    if (n > counts[eye+"bounded"] or counts[eye+"bounded"] > counts[eye+"candidates"]
                            or bulk > counts[eye+"indices"] or bool(n) != bool(bulk)):
                        raise ValueError(f"Inconsistent scenery counters at line {number}")
                evidence.update(counts)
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
        complete = dict(d, intervals=intervals, scenes=scenes, elapsed_ms=ms, **evidence)
    if complete is not None:
        yield complete


def performance(rows):
    # The reported target is sampled on the game thread. A scale change
    # during a window can make this differ from the first submitted frame.
    ms = math.fsum(row["elapsed_ms"] for row in rows)
    def hz(key):
        return round(sum(row[key] for row in rows) * 1000 / ms, 2)

    gpu = sum(row.get("gpu_samples", 0) for row in rows)
    gpu_ms = math.fsum(row["gpu_mean_ms"] * row["gpu_samples"] for row in rows if row.get("gpu_samples"))
    measured = [row for row in rows if row["joined"] >= .9 * row["pairs"] and row["pairs"]]
    rates = sorted(row["changes"] * 1000 / row["elapsed_ms"] for row in measured)
    measured_ms = math.fsum(row["elapsed_ms"] for row in measured)
    pose_hz = round(sum(row["changes"] for row in measured) * 1000 / measured_ms, 2) if measured else None
    longest = max((r for r in rows if r.get("continuous")), key=lambda r: r["longest_ms"], default=None)
    hold = None
    if longest and "pair_gap_ms" in longest:
        hold = dict(serial=longest["serial"], repeated_pairs=longest["repeated_pairs"],
                    peak_pair_gap_ms=longest["pair_gap_ms"])
    # A Nexus callback can follow the XR boundary by part of a frame.
    # Never divide game callbacks by the elapsed time on the XR thread.
    game = [r for r in rows if "post_intervals" in r]
    posts = None
    if game:
        seconds = math.fsum(r["post_ms"] for r in game) / 1000
        posts = dict(windows=len(game),
                     per_s=round(sum(r["post_intervals"] for r in game) / seconds, 2),
                     longest_ms=max(r["post_longest_ms"] for r in game),
                     gaps_100=sum(r["post_gaps_100"] for r in game),
                     gaps_200=sum(r["post_gaps_200"] for r in game))
    return dict(windows=len(rows), game_posts=posts, stereo_per_s=hz("intervals"), scenes_per_s=hz("scenes"),
                joined_windows=len(measured), pose_changes_per_s=pose_hz,
                median_changes_per_s=round(statistics.median(rates), 2) if rates else None,
                slow_tenth_per_s=round(rates[math.ceil(len(rates) * .1) - 1], 2) if rates else None,
                longest_hold_ms=longest["longest_ms"] if longest else None, longest_hold_detail=hold,
                gpu_samples=gpu, gpu_mean_ms=round(gpu_ms / gpu, 2) if gpu else None)


def movement_limits(rows):
    """Find sustained low rates and short freezes without mixing in idle periods.

    A slow stereo frame can occur *inside* a hold with other repeated pairs.
    Record both facts. A desktop gap in the same reporting interval is
    context, not proof that the two events overlapped.
    """
    moving = [(i, r) for i, r in enumerate(rows, 1)
              if r.get("moving_scenes") or r.get("moving_poses")]
    measured = [(i, r) for i, r in moving if r["pairs"] and 10*r["joined"] >= 9*r["pairs"]
                and not (r["mixed"] or r["eye_mismatch"] or r["backward"])]
    slow = [(i, r) for i, r in measured if 1000*r["changes"] <= 5*r["elapsed_ms"]]
    holds = [(i, r) for i, r in measured if r.get("continuous")]

    def details(item):
        if not item:
            return None
        i, r = item
        hz = 1000/r["elapsed_ms"]
        post_hz = r["post_intervals"]*1000/r["post_ms"] if r.get("post_ms") else None
        return dict(window=i, serial=r["serial"],
                    pose_per_s=round(r["changes"]*hz, 2), stereo_per_s=round(r["intervals"]*hz, 2),
                    scenes_per_s=round(r["scenes"]*hz, 2),
                    game_posts_per_s=round(post_hz, 2) if post_hz is not None else None,
                    game_peak_gap_ms=r.get("post_longest_ms"),
                    gpu_mean_ms=r.get("gpu_mean_ms") if r.get("gpu_samples") else None,
                    withheld=r.get("withheld"), longest_hold_ms=r.get("longest_ms"),
                    repeated_pairs=r.get("repeated_pairs"), peak_pair_gap_ms=r.get("pair_gap_ms"))

    return dict(movement_windows=len(moving), comparable_windows=len(measured),
                at_most_five_changes_per_s=len(slow),
                of_those_stereo_above_five=sum(1000*r["intervals"] > 5*r["elapsed_ms"] for _, r in slow),
                slowest=details(min(measured, key=lambda t: t[1]["changes"]/t[1]["elapsed_ms"], default=None)),
                windows_with_hold_timing=len(holds),
                holds_reaching_200_ms=sum(r["holds_200"] for _, r in holds) if holds else None,
                longest=details(max(holds, key=lambda t: t[1]["longest_ms"], default=None)))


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
    # The meter is cumulative for one runtime. Adding these across rows
    # overcounts every interval. Never borrow another session's counters.
    if "gpu_queries" in rows[-1]:
        inputs["latest_gpu_queries"] = rows[-1]["gpu_queries"]
    for group, keys in (("geometry", INPUT_KEYS[:-3]), ("split", INPUT_KEYS[-3:]), ("readback", BUSY_KEYS),
                        ("delivery", DELIVERY_KEYS), ("recovery", RECOVERY_KEYS),
                        ("transfers", TRANSFER_KEYS), ("scenery", SCENERY_KEYS)):
        observed = [r for r in rows if keys[0] in r]
        if observed:
            inputs[group] = dict(reporting_windows=len(observed),
                                 **{key: sum(r[key] for r in observed) for key in keys})
    if "scenery" in inputs:
        # Independent masks make asymmetric skips normal. These are CPU
        # submission counts, never the count of rejected GPU triangles.
        group = inputs["scenery"]
        for eye in ("left_", "right_"):
            indices = group[eye+"indices"]
            group[eye+"skipped_fraction"] = round(group[eye+"saved_indices"] / indices, 5) if indices else None
    measured = [r for r in rows if "continuous" in r]
    cadence = {}
    if measured:
        cadence = {k: sum(r[k] for r in measured)
                   for k in ("continuous", "advances", "holds_100", "holds_200", "early_builds")}
        cadence["windows"] = len(measured)
        cadence["longest_ms"] = max((r["longest_ms"] for r in measured if r["continuous"]), default=None)
        cadence["peak_launch_ms"] = max((r["peak_launch_ms"] for r in measured if r["early_builds"]), default=None)
    targets = {}
    motion = {}
    for row in rows:
        if "withheld" in row:
            name = "movement" if row["moving_scenes"] or row["moving_poses"] else "no_movement_recorded"
            motion.setdefault(name, []).append(row)
        if "target" in row:
            name = f"{row['target']} world / {row['display']} eye / {'auto' if row['adaptive'] else 'fixed'}"
            targets.setdefault(name, []).append(row)
    by_motion = {}
    for name, group in motion.items():
        stats = performance(group)
        stats["withheld"] = sum(row["withheld"] for row in group)
        for key in ("opaque_matches", "holds_100", "holds_200"):
            recorded = [row[key] for row in group if key in row]
            if recorded:
                stats[key] = sum(recorded)
                stats[key + "_windows"] = len(recorded)
        by_motion[name] = stats
    return dict(windows=len(rows), cadence=cadence, elapsed_ms=round(ms, 2), totals=totals,
                by_motion=by_motion,
                performance=performance(rows), by_target={k: performance(v) for k, v in targets.items()},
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
    parser.add_argument("--stalls", action="store_true", help="Compare game, stereo and player rates during movement")
    args = parser.parse_args()
    with args.log.open(encoding="utf-8-sig", errors="replace") as file:
        rows = list(windows(file))
    result = summarize(rows)
    if args.stalls:
        result["movement_limits"] = movement_limits(rows)
    if args.windows:
        result["measurements"] = rows
    print(json.dumps(result, indent=2, allow_nan=False))
