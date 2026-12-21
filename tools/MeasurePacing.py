"""Compare completed stereo reports at each eye size with optional SteamVR events.

Only times and numeric measurements are returned. Nexus reports a completed
window on a later game frame. Treat overlap as approximate, never as causality.
"""
import argparse
import datetime as dt
import json
import math
import re
from collections import defaultdict
from pathlib import Path

NEXUS = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\.(\d{1,3})\s+\[GW2 VR\]\s+\[INFO\]\s+(.+)")
SIZE = re.compile(r"OpenXR stereo active at (\d+) x (\d+) per eye\.")
WINDOW = re.compile(
    r"Stereo window (\d+)\. Intervals (\d+), fresh (\d+), period ([\d.]+) to [\d.]+ ms, "
    r"changes \d+, elapsed ([\d.]+) ms, p95 \d+ ms, peak ([\d.]+) ms, "
    r"over two periods (\d+), with fresh \d+, prediction gaps (\d+)\.")
WORK = re.compile(
    r"Stereo work (\d+)\. Worker peak ms prepare ([\d.]+) eyes ([\d.]+) submission ([\d.]+)\. "
    r"Over period (\d+), with fresh \d+\. GPU eye spans (\d+), mean ([\d.]+) peak ([\d.]+) ms, "
    r"over period (\d+)\.")
AGE = re.compile(r" World age mean ([\d.]+) peak ([\d.]+) ms, longest refresh ([\d.]+) ms\.")
STEAM = re.compile(r"^\w+ (\w+) +(\d+) (\d{4}) (\d\d:\d\d:\d\d\.\d{3}) ")
MONTHS = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()


def steam_time(line):
    match = STEAM.match(line)
    if match:
        month, day, year, clock = match.groups()
        try:
            date = dt.date(int(year), MONTHS.index(month) + 1, int(day))
            return dt.datetime.combine(date, dt.time.fromisoformat(clock))
        except ValueError:
            pass
    return None


def measurements(lines):
    size = changed = pending = None
    for raw in lines:
        message = NEXUS.match(raw)
        if not message:
            continue
        date, millis, text = message.groups()
        # Nexus writes the integer millisecond field without leading zeroes.
        stamp = dt.datetime.fromisoformat(date) + dt.timedelta(milliseconds=int(millis))
        m = SIZE.match(text)
        if m:
            size = "x".join(m.groups())
            changed = stamp
            pending = None
            continue
        m = WINDOW.match(text)
        if m:
            number, pairs, fresh, period, elapsed, peak, slow, gaps = m.groups()
            span = float(elapsed)
            if (not 0 < span <= 6000 or not 0 < float(period) <= 100 or not int(pairs)
                    or max(map(int, (fresh, slow, gaps))) > int(pairs)):
                raise ValueError("Invalid interval counts in stereo report")
            begin = stamp - dt.timedelta(milliseconds=span)
            # A resize can span a reporting boundary. Keep that observation
            # separate from measurements made entirely at one resolution.
            key = size if changed and begin >= changed else "transition_or_unknown"
            pending = dict(start=begin, end=stamp, size=key, number=int(number), pairs=int(pairs),
                           fresh=int(fresh), elapsed_ms=span, period_ms=float(period),
                           peak_ms=float(peak), slow=int(slow), gaps=int(gaps))
            age = AGE.match(text, m.end())
            if age:
                mean, high, gap = map(float, age.groups())
                pending.update(age_ms=mean, oldest_ms=high, refresh_gap_ms=gap)
            continue
        m = WORK.match(text)
        if m and pending:
            row, pending = pending, None
            number, prepare, eyes, submit, over, samples, mean, peak, late = m.groups()
            if int(number) != row["number"] or abs((stamp - row["end"]).total_seconds()) > .5:
                continue
            if int(late) > int(samples) or int(samples) > row["pairs"] or int(over) > row["pairs"]:
                raise ValueError("Invalid timing counts in worker report")
            yield dict(row, prepare_ms=float(prepare), eyes_ms=float(eyes), submit_ms=float(submit),
                       worker_over=int(over), gpu_samples=int(samples), gpu_mean_ms=float(mean),
                       gpu_peak_ms=float(peak), gpu_over=int(late))


def summary(rows):
    def total(key):
        return sum(row[key] for row in rows)

    ms, samples, pairs = total("elapsed_ms"), total("gpu_samples"), total("pairs")
    avg = math.fsum(row["gpu_samples"] * row["gpu_mean_ms"] for row in rows)
    worst = {k: max(r[k] for r in rows)
             for k in ("peak_ms", "prepare_ms", "eyes_ms", "submit_ms")}
    worst["gpu_peak_ms"] = max((r["gpu_peak_ms"] for r in rows if r["gpu_samples"]), default=None)
    ages = [r for r in rows if "age_ms" in r]
    age_count = sum(r["pairs"] for r in ages)
    mean_age = math.fsum(r["age_ms"] * r["pairs"] for r in ages)
    if ages:
        worst.update({k: max(r[k] for r in ages) for k in ("oldest_ms", "refresh_gap_ms")})
    return dict(windows=len(rows), seconds=round(ms/1000, 2), intervals=pairs,
                submissions_per_s=round(pairs * 1000/ms, 2),
                scenes_per_s=round(total("fresh") * 1000/ms, 2),
                scene_age_intervals=age_count, mean_scene_age_ms=round(mean_age/age_count, 2) if age_count else None,
                intervals_over_two_periods=total("slow"), prediction_gaps=total("gaps"),
                worker_over_period=total("worker_over"), gpu_samples=samples,
                sampled_gpu_mean_ms=round(avg/samples, 2) if samples else None,
                sampled_gpu_over_period=total("gpu_over") if samples else None, worst_ms=worst)


def report(nexus, compositor=None, server=None, detail=False):
    rows = list(measurements(nexus))
    by_size = defaultdict(list)
    for row in rows:
        by_size[row["size"]].append(row)
    result = {"windows": len(rows), "sizes": {k: summary(v) for k, v in by_size.items()}}
    if not rows:
        return result
    if compositor is not None or server is not None:
        # Do not infer missing network information from the compositor or
        # vice versa. One event can fall near two delayed reports.
        matched = set()
        events, coverage = {}, {}
        for lines, phrase, name in (
                (compositor, "[Compositor] AcquireSync FAILED with WAIT_TIMEOUT", "sync_timeouts"),
                (server, "SVLFEC::ReportStreamReset()", "stream_resets")):
            if lines is None:
                continue
            count = 0
            first = last = None
            for line in lines:
                stamp = steam_time(line)
                if stamp is None:
                    continue
                first = min(first or stamp, stamp)
                last = max(last or stamp, stamp)
                if phrase not in line:
                    continue
                candidates = [i for i, row in enumerate(rows) if row["start"] <= stamp < row["end"]]
                if not candidates:
                    continue
                index = min(candidates, key=lambda i: rows[i]["end"])
                row = rows[index]
                count += 1
                row[name] = row.get(name, 0) + 1
                matched.add(index)
            # A rotated file or a log from another day cannot establish a
            # zero. The range between records is only an upper bound on
            # coverage, since logging may stop and restart.
            touched = sum(r["start"] <= last and r["end"] > first for r in rows) if first else 0
            covered = sum(first <= r["start"] and r["end"] <= last for r in rows) if first else 0
            coverage[name] = dict(overlap=touched, full=covered)
            events[name] = count if touched else None
        result["steamvr_events_in_reported_intervals"] = events
        result["windows_in_steamvr_log_span"] = coverage
        result["windows_overlapping_events"] = len(matched)
        if matched:
            result["overlap"] = summary([rows[i] for i in sorted(matched)])
        if len(matched) < len(rows):
            result["other_windows"] = summary([r for i, r in enumerate(rows) if i not in matched])
    if detail:
        result["detail"] = [dict(r, start=r["start"].isoformat(timespec="milliseconds"),
                                 end=r["end"].isoformat(timespec="milliseconds")) for r in rows]
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nexus", type=Path)
    parser.add_argument("--compositor", type=Path)
    parser.add_argument("--server", type=Path)
    parser.add_argument("--windows", action="store_true")
    args = parser.parse_args()

    def read(path):
        with path.open(encoding="utf-8-sig", errors="replace") as lines:
            yield from lines

    print(json.dumps(report(read(args.nexus), read(args.compositor) if args.compositor else None,
                            read(args.server) if args.server else None, args.windows), indent=2))
