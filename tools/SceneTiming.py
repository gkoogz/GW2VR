"""Motion host summary. The display can use one pair on several refreshes."""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

from MotionTiming import percentile, read, report


def measure(data, start=4, end=30):
    basic = report(data, start, end)
    if basic[0] != "worker":
        raise ValueError("Choose True VR with the independent renderer")
    shown = [r for r in data if start <= r["s"] < end and r["projected"]]
    elapsed = (shown[-1]["submit"] - shown[0]["submit"]) / 1000
    key = "pose sceneAge pairAge eligible reused saved calls creates build waiting blocks"
    if not set(key.split()).issubset(shown[0]):
        raise ValueError("Missing stage counters")
    transitions = list(zip(shown, shown[1:]))
    pairs = [b for _, b in transitions if b["fresh"]]
    pair_gaps = [b["submit"] - a["submit"] for a, b in zip(pairs, pairs[1:])]
    scene = [b for a, b in transitions if b["scene"] and b["scene"] != a["scene"]]
    gaps = [b["submit"] - a["submit"] for a, b in zip(scene, scene[1:])]
    if len(gaps) < 1:
        raise ValueError("Too few distinct scenes")
    # One timestamp per actual submission, including repeats and gaps.
    # Some views do not have an identifiable nearby animated actor.
    motion = [(a["pose"], b["pose"]) for a, b in transitions if a["pose"] and b["pose"]]
    def avg(k):
        return fmean(r[k] for r in scene)
    result = dict(Hz=float(basic[5]), long=int(basic[7]), game=float(basic[8]),
                  pairs=float(basic[9]), scenes=len(scene)/elapsed,
                  firstAge50=percentile([r["sceneAge"] for r in scene], .5),
                  firstAge95=percentile([r["sceneAge"] for r in scene], .95),
                  pairAge50=percentile([r["pairAge"] for r in shown], .5),
                  pairAge95=percentile([r["pairAge"] for r in shown], .95),
                  pairGap95=percentile(pair_gaps, .95) if pair_gaps else None,
                  poseAdvances=sum(b > a for a, b in motion)/elapsed if motion else None,
                  poseCoverage=100*len(motion)/len(transitions),
                  reversals=sum(b < a for a, b in motion) if motion else None,
                  age50=percentile([r["sceneAge"] for r in shown], .5),
                  age95=percentile([r["sceneAge"] for r in shown], .95),
                  gap95=percentile(gaps, .95))
    # If the display skipped source IDs, a count of observed changes alone
    # understates the supply. A reset or jump also needs investigation.
    for name in ("source", "scene"):
        result[name+"Breaks"] = sum((b[name]-a[name]) not in (0, 1) for a, b in transitions)
    # These counters sample recent work. They are useful for explaining
    # costs, not a unique tally of GPU operations or proof of image parity.
    eligible = avg("eligible")
    if any(not 0 <= r["reused"] <= r["eligible"] for r in scene):
        raise ValueError("Inconsistent mesh counters")
    result.update(draws=avg("calls"), creates=avg("creates"),
                  meshHit=100*avg("reused")/eligible if eligible else None,
                  cold=sum(r["eligible"] > 0 and not r["reused"] for r in scene),
                  savedMiB=avg("saved")/(1 << 20), waiting=avg("waiting"), blocks=avg("blocks"))
    # Durations are emitted once on completion, not per display refresh.
    for name in ["draw", "fence", "decode", "queue", "upload", "build", "adopt"]:
        samples = [r[name] for r in shown if r.get(name, 0) > 0]
        result[name] = fmean(samples) if samples else None
    if "tiles" in shown[0]:
        if any(not 0 <= r["recycled"] <= r["tiles"] or r["failedTiles"] < 0 for r in shown):
            raise ValueError("Inconsistent texture counters")
        result.update(tiles=avg("tiles"), allocations=avg("tiles")-avg("recycled"),
                      lost=max(r["failedTiles"] for r in shown),
                      tileMiB=avg("tileBytes")/(1 << 20))
    return result


def group(rows):
    """Equal weight per run. Counts are totals, missing data stays absent."""
    if not rows:
        raise ValueError("No runs to summarize")
    counts = {"cold", "long", "reversals", "sourceBreaks", "sceneBreaks"}
    result = {}
    for name in dict.fromkeys(k for row in rows for k in row):
        values = [row.get(name) for row in rows]
        if None in values:
            result[name] = None
        elif name in counts:
            result[name] = sum(values)
        elif name == "lost":
            result[name] = max(values)
        else:
            result[name] = fmean(values)
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    parser.add_argument("--summary", action="store_true",
                        help="Add equal-run means, total cold, long and reversal counts, worst tile loss")
    options = parser.parse_args()
    if not 0 <= options.start < options.end <= 30:
        parser.error("Choose an interval within the 30 second sample")
    rows = []
    for path in options.paths:
        try:
            row = measure(read(path), options.start, options.end)
        except (OSError, ValueError) as exc:
            parser.error(f"{path.name}: {exc}")
        rows.append((path.name, row))
    if options.summary:
        rows.append(("summary", group([row for _, row in rows])))
    keys = dict.fromkeys(k for _, row in rows for k in row)
    print("file", *keys)
    for name, row in rows:
        print(name, *("-" if row.get(k) is None else round(row[k], 2) for k in keys))
