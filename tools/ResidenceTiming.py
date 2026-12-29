"""Measure work avoided independently of displayed frames or game posts."""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

from SceneTiming import measure, read
from MotionTiming import percentile


def occupancy(rows, target=53):
    """Time between first draw and release of private copies, per observed import."""
    if target <= 0:
        raise ValueError("Expected positive rate")
    budget = 2000 / target  # Two lanes, in milliseconds.
    keys = ("draw", "fence", "decode", "queue", "upload")
    spans = [tuple(r[k] for k in keys) for r in rows
             if all(r.get(k, 0) > 0 for k in keys)]
    if not spans:
        return {}
    totals = [sum(row) for row in spans]
    missed = sum(t > budget for t in totals)
    result = dict(observed=len(spans), occupied=fmean(totals), occupied95=percentile(totals, .95),
                  over=missed, budget=budget)
    # Independent optimistic bounds. Eliminating one stage may move the
    # bottleneck to another. These counts can overlap and cannot be added.
    for i, k in enumerate(keys):
        result[k + "Rescue"] = sum(t > budget >= t - row[i] for row, t in zip(spans, totals))
    return result


def changes(rows):
    """The producer and importer lifetime counters may include unseen packets."""
    counters = ("compared unchanged cachedBC skippedBC checkedBytes cachedBytes lateDiff "
                "predicated rejected submitFailed seeds cancelled paired recorded submittedBC "
                "freshStarts streamRequests streamHits streamCreateUs immutableTiles immutableHits "
                "immutableBytes immutableSaved timeGain timeHold").split()
    if not rows or "compared" not in rows[0]:
        raise ValueError("No resident texture audit")
    result = {}
    for field in counters:
        if field not in rows[0]:
            continue
        values = [r[field] for r in rows]
        if any(a > b for a, b in zip(values, values[1:])):
            raise ValueError(f"Counter reset during take: {field}")
        result[field] = int(values[-1] - values[0])
    return result


def study(data, start=4, end=30):
    info = measure(data, start, end)
    shown = [r for r in data if start <= r["s"] < end and r["projected"]]
    stats = changes(shown)
    info["adjacentPct"] = 100 * sum(r["adjacent"] for r in shown) / len(shown)
    fresh = sum(b["scene"] != a["scene"] and bool(b["scene"]) for a, b in zip(shown, shown[1:]))
    if not fresh:
        raise ValueError("No fresh scenes")
    # A ratio of work over time, not a byte-for-byte accounting for one packet.
    for field, label in [("cachedBytes", "savedPerScene"), ("checkedBytes", "checkedPerScene"),
                         ("skippedBC", "copiesPerScene")]:
        info[label] = stats[field] / fresh / (1 if field == "skippedBC" else 1048576)
    info.update(stats)
    info.update(occupancy(shown))
    return info


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+", help="Pace file or take folder")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    args = parser.parse_args()
    keys = ("game scenes pairs age95 adjacentPct upload build blocks lost tileMiB checkedPerScene savedPerScene "
            "copiesPerScene compared unchanged cachedBC lateDiff predicated rejected submitFailed seeds "
            "cancelled paired recorded submittedBC freshStarts streamRequests streamHits streamCreateUs "
            "immutableTiles immutableHits immutableBytes immutableSaved timeGain timeHold observed occupied "
            "occupied95 budget over drawRescue fenceRescue decodeRescue queueRescue uploadRescue").split()
    print("take", *keys, sep="\t")
    for root in args.paths:
        for path in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            sample = study(read(path), args.start, args.end)
            print(path.stem, *(round(sample[k], 3) if sample.get(k) is not None else "-" for k in keys), sep="\t")
