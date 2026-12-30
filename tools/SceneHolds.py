"""Measure runs of unchanged scene or pair IDs in valid True VR traces.

One row per displayed refresh. A 4-refresh scene hold at 80 Hz means
the content persisted for about 50 ms. A different pair may have
rendered that same scene from a newer viewpoint in the meantime.
"""
from argparse import ArgumentParser
from bisect import bisect_right
from pathlib import Path
from statistics import median

from CopyTiming import read as trace
from MotionTiming import percentile, read
from SceneDelivery import explain


def runs(rows, key):
    """Exclude both cut edges. Count only finished intervals."""
    indices = [i for i in range(1, len(rows))
               if rows[i][key] != rows[i-1][key]]
    return list(zip(indices, indices[1:]))


def measure(rows, jobs, start=10, end=26):
    # Validate clocks, pair IDs, and exact timing on the real inputs,
    # including a stale receipt held over several refreshes.
    explain(rows, jobs, start, end)
    v = [r for r in rows if start <= r["s"] < end]
    if len(v) < 3 or v[-1]["s"] - v[0]["s"] < end-start-.1:
        raise ValueError("Incomplete display window")
    spans = [y["submit"]-x["submit"] for x, y in zip(v,v[1:])]
    ms = median(spans)
    if ms <= 0 or min(spans) <= 0:
        raise ValueError("Non-monotone display clock")
    steps = runs(v, "scene")
    pairs = runs(v, "adTick")
    if not steps or not pairs:
        raise ValueError("Need two changes of scene and pair")
    gaps = [v[b]["submit"] - v[a]["submit"] for a, b in steps]
    # A repeated submit of the same ID has a larger age. Report the
    # first observed submit of each complete interval separately.
    scene_first = [v[a]["submit"] - v[a]["sdBegan"] for a, _ in steps]
    pair_first = [v[a]["submit"] - v[a]["adBegan"] for a, _ in pairs]
    if min(scene_first) < 0 or min(pair_first) < 0:
        raise ValueError("Future work reached the display")
    result = dict(refresh=ms, gaps=sum(s > ms*1.5 for s in spans),
                  sceneFirst50=median(scene_first), sceneFirst95=percentile(scene_first,.95),
                  pairFirst50=median(pair_first), pairFirst95=percentile(pair_first,.95),
                  scenes4=sum(b-a>=4 for a, b in steps),
                  pairs4=sum(b-a>=4 for a, b in pairs),
                  scenes3=sum(b-a>=3 for a, b in steps),
                  maxSceneMs=max(gaps), p99SceneMs=percentile(gaps,.99),
                  pairAge95=percentile([r["pairAge"] for r in v],.95))
    # Cumulative producer counters are independent of the scene. The
    # latest timestamp may collapse several deferrals onto one sample.
    for keys in (("inQuiet", "inQuietLate"), ("marginTried", "marginNew", "marginOld"), ("fitRefused",)):
        if not any(k in v[0] for k in keys):
            continue
        for k in keys:
            if any(k not in row or row[k] < 0 or row[k] != int(row[k]) for row in v):
                raise ValueError("Missing or fractional counter " + k)
            if any(y[k] < x[k] for x, y in zip(v, v[1:])):
                raise ValueError("Reset counter " + k)
            result[k] = int(v[-1][k] - v[0][k])
    for k in ("inSettleMs", "marginMs", "fitBuild"):
        if any(k in r for r in v):
            value = v[0].get(k)
            if (value is None or value < 0 or value != int(value)
                    or any(row.get(k) != value for row in v)):
                raise ValueError("Policy changed in the middle of a turn")
            result[k] = int(value)
    if "marginTried" in result:
        if abs(result["marginTried"] - result["marginNew"] - result["marginOld"]) > 2:
            raise ValueError("Unbalanced margin attempts")
    stamps = [r["inQuietMs"] for r in v if "inQuietMs" in r]
    if stamps and (len(stamps) != len(v) or stamps[0] < 0 or
                   any(b < a for a, b in zip(stamps, stamps[1:]))):
        raise ValueError("Invalid deferral clock")
    times = sorted({stamp for stamp in stamps if stamp > 0})
    delayed = busy = redraws = 0
    late = []
    for a, b in steps:
        left, right = v[a], v[b]
        at = bisect_right(times, left["sdSealed"])
        if b-a >= 4 and at < len(times) and times[at] < right["sdBegan"]:
            delayed += 1
        # Include only redraws we observed. A skipped scene ID could
        # correspond to a newer pair that did not reach the display.
        repeated = [v[j] for j in range(a+1, b) if v[j]["adTick"] != v[j-1]["adTick"]]
        redraws += len(repeated)
        inside = [right["sdBuilt"] - r["adBegan"] for r in repeated
                  if right["sdUploaded"] <= r["adBegan"] < right["sdBuilt"]]
        late.extend(inside)
        if b-a >= 4 and inside:
            busy += 1
    result.update(redraws=redraws, duringBuild=len(late), scene4DuringBuild=busy)
    if stamps:
        result["scene4DuringQuiet"] = delayed
    if late:
        result["remaining50"] = median(late)
    return result


def run(path, start=10, end=26):
    gpu = path.with_name(path.name.replace("pace-", "copytime-"))
    return measure(read(path), trace(gpu), start, end)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    for path in args.paths:
        data = run(path, args.start, args.end)
        print(path.stem, *(f"{k} {v:.3f}" for k, v in data.items()))
