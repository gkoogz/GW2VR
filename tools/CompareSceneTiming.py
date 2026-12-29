"""Match equal seconds of a camera path by draws and optional workload measures."""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

from SceneTiming import measure, read, report


# Mean of one-second summaries. Keep totals and tail counts in the full
# take report so an interval across a window boundary cannot disappear.
fields = ("draws", "game", "pairs", "scenes", "age50", "age95",
          "pairAge50", "pairAge95", "draw", "decode", "upload", "build",
          "tileMiB", "queue", "gap95", "pairGap95", "poseCoverage")


def windows(data, start=4, end=30):
    if not 0 <= start < end:
        raise ValueError("Expected an increasing nonnegative interval")
    signature = report(data, start, end)[:3]
    rows = [measure(data, t, t + 1) for t in range(start, end)]
    if data and "adjacent" in data[0]:
        for t, row in enumerate(rows, start):
            samples = [r["adjacent"] for r in data if t <= r["s"] < t + 1 and r["projected"]]
            row["adjacentPct"] = 100 * fmean(samples)
    return signature, rows


def means(rows):
    return {key: fmean(row[key] for row in rows)
            if all(row.get(key) is not None for row in rows) else None
            for key in fields}


def match(candidate, controls, tolerance=.10, tile_tolerance=None, pose_points=None, adjacent_points=None):
    if not controls or not 0 <= tolerance <= 1:
        raise ValueError("Expected at least one control and a tolerance in [0, 1]")
    signature, trial = candidate
    if any(sig != signature or len(rows) != len(trial) for sig, rows in controls):
        raise ValueError("Use the same mode, eye size, refresh rate and duration")
    if tile_tolerance is not None:
        if not 0 <= tile_tolerance <= 1:
            raise ValueError("Tile tolerance must be in [0, 1]")
        for _, rows in [candidate, *controls]:
            if any(row.get("tileMiB") is None for row in rows):
                raise ValueError("All samples need tile counters")
    if pose_points is not None:
        if not 0 <= pose_points <= 100:
            raise ValueError("Pose coverage tolerance must be in [0, 100] percentage points")
        for _, rows in [candidate, *controls]:
            if any(row.get("poseCoverage") is None or not 0 <= row["poseCoverage"] <= 100 for row in rows):
                raise ValueError("All samples need valid pose coverage")
    if adjacent_points is not None:
        if not 0 <= adjacent_points <= 100:
            raise ValueError("Expected adjacent capture tolerance in [0, 100]")
        for _, rows in [candidate, *controls]:
            if any(not 0 <= row.get("adjacentPct", -1) <= 100 for row in rows):
                raise ValueError("All samples need adjacent capture coverage")
    matched = []
    for i, row in enumerate(trial):
        ref = [rows[i] for _, rows in controls
               if abs(rows[i]["draws"] - row["draws"]) <= tolerance * row["draws"]
               and (tile_tolerance is None or
                    abs(rows[i]["tileMiB"] - row["tileMiB"]) <= tile_tolerance * row["tileMiB"])
               and (pose_points is None or
                   abs(rows[i]["poseCoverage"] - row["poseCoverage"]) <= pose_points)
               and (adjacent_points is None or
                    abs(rows[i]["adjacentPct"] - row["adjacentPct"]) <= adjacent_points)]
        if ref:
            matched.append((means(ref), row))
    return matched


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--pair", type=Path, action="append", nargs="+", required=True,
                        help="One candidate followed by its control take(s). Repeat for other paths.")
    parser.add_argument("--tolerance", type=float, default=.10)
    parser.add_argument("--start", type=int, default=4)
    parser.add_argument("--end", type=int, default=30)
    parser.add_argument("--adjacent-points", type=float,
                        help="Also match the share of frames with adjacent capture in percentage points")
    parser.add_argument("--tile-tolerance", type=float,
                        help="Also match the logical material payload, before any texture skips")
    parser.add_argument("--pose-points", type=float,
                        help="Also match actor pose coverage within this many percentage points")
    args = parser.parse_args()
    results = []
    total = 0
    for paths in args.pair:
        try:
            trial, *controls = (windows(read(path), args.start, args.end) for path in paths)
            matches = match(trial, controls, args.tolerance, args.tile_tolerance, args.pose_points, args.adjacent_points)
        except (OSError, ValueError) as exc:
            parser.error(str(exc))
        total += len(trial[1])
        results.extend(matches)
        print(paths[0].name, len(matches), "of", len(trial[1]))
    if not results:
        parser.error("No overlapping workload windows")
    print("Matched", len(results), "of", total, "seconds")
    print("group", *fields)
    for label, rows in zip(("reference", "trial"), zip(*results)):
        print(label, *("-" if value is None else round(value, 2) for value in means(rows).values()))
