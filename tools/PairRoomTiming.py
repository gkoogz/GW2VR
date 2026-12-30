"""Account for app-side pair spacing, and randomized binding times within each post."""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read
from SceneTiming import measure


def analyze(rows, start=4, end=30):
    base = measure(rows, start, end)
    shown = [r for r in rows if start <= r["s"] < end and r["projected"] and r["geometry"]]
    if len(shown) < 2 or "prPeriods" not in shown[0]:
        raise ValueError("Expected a measured pair interval")
    def count(k):
        series = [r[k] for r in shown]
        if any(a > b for a, b in zip(series, series[1:])):
            raise ValueError("Counter reset in " + k)
        return series[-1] - series[0]
    result = {k: base[k] for k in ("game", "scenes", "pairs", "firstAge95", "pairAge95", "age95")}
    n = count("prPeriods")
    result["periods"] = n
    # The pacing guard disallows early starts while the display is missing
    # deadlines. No eligible periods says nothing about the cost of drawing.
    for k in ("Total", "Submit", "Flight", "Idle", "Room", "Tail"):
        value = count("pr" + k + "Us")
        if n:
            result[k + "Ms"] = value / (1000 * n)
    for k in ("Useful", "Early", "Packet", "Shift"):
        value = count("pr" + k)
        if n:
            result[k + "Pct"] = 100 * value / n
    for group, phases in (
        ("pi", ("Prepare", "Images", "Left", "Right", "Retire", "Flush")),
        ("pp", ("Entry", "Adopt", "Import", "Seat", "Animate", "Survey", "Finish")),
    ):
        if group + "NewN" not in shown[0]:
            continue
        for prefix in (group + "New", group + "Again"):
            pairs = count(prefix + "N")
            result[prefix + "N"] = pairs
            for phase in phases:
                micros = count(prefix + phase + "Us")
                if pairs:
                    result[prefix + phase + "Ms"] = micros / (1000 * pairs)
    if "dbPilotDraws" not in shown[0]:
        return result
    for arm in ("Control", "Pilot"):
        draws = count("db" + arm + "Draws")
        result[arm + "Draws"] = draws
        if draws:
            result[arm + "Us"] = count("db" + arm + "Us") / draws
            for k in ("Admit", "Material"):
                result[arm + k + "Pct"] = 100 * count("db" + arm + k) / draws
    result["omSaved"], result["psForwarded"] = count("dbTargets"), count("dbPixels")
    if result.get("ControlUs") and "PilotUs" in result and count("coPosts"):
        result["dbSavedPct"] = 100 * (1 - result["PilotUs"] / result["ControlUs"])
        # Only the within-command mean changes were measured. This is a
        # per-post projection, not a gain in end-to-end time or throughput.
        result["dbEstimatedMs"] = (result["ControlUs"] - result["PilotUs"]) * (
            result["ControlDraws"] + result["PilotDraws"]) / (1000 * count("coPosts"))
    return result


if __name__ == "__main__":
    p = ArgumentParser(description=__doc__)
    p.add_argument("paths", type=Path, nargs="+")
    p.add_argument("--start", type=float, default=4)
    p.add_argument("--end", type=float, default=30)
    args = p.parse_args()
    records = []
    for f in args.paths:
        for path in sorted(f.glob("pace-*.tsv")) if f.is_dir() else [f]:
            records.append((path.stem, analyze(read(path), args.start, args.end)))
    keys = dict.fromkeys(k for _, row in records for k in row)
    print("take", *keys, sep="\t")
    for sample, values in records:
        print(sample, *(round(values[k], 4) if k in values else "-" for k in keys), sep="\t")
