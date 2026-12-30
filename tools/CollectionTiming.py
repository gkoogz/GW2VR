"""Elapsed game-side collection costs, sampled once per eight posts."""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read
from SceneTiming import measure


phases = "Idle Wait Color Pickup Prelight Reject Resident Other Surface Material ResidentMat Match".split()


def analyze(rows, start=4, end=30):
    result = measure(rows, start, end)
    interval = [r for r in rows if start <= r["s"] < end and r["projected"]]
    if len(interval) < 2 or "coPosts" not in interval[0]:
        raise ValueError("Expected a motion take with command timing")

    def changes(k):
        first = last = interval[0][k]
        for r in interval[1:]:
            if r[k] < last:
                raise ValueError(f"Counter reset during interval: {k}")
            last = r[k]
        return last - first

    n = changes("coSamples")
    result.update(posts=changes("coPosts"), samples=n, colorPosts=changes("coColorPosts"),
                  overflow=changes("coOverflow"))
    if n <= 0 or result["overflow"] > 0:
        raise ValueError("Incomplete posts in sampling interval")
    for phase in phases:
        result[phase + "Ms"] = changes("co" + phase + "Us") / (1000 * n)
        result[phase + "N"] = changes("co" + phase + "N") / n
    if "coViewportN" in interval[0]:
        result["ViewportMs"] = changes("coViewportUs") / (1000 * n)
        result["ViewportN"] = changes("coViewportN") / n
        if (result["ViewportMs"] > result["PrelightMs"] + .001 / n
                or result["ViewportN"] > result["PrelightN"]):
            raise ValueError("Viewport refusals exceed the enclosing prelight cost")
    # Only these three outer clocks are disjoint. Pickup includes the
    # previous packet, separated from the draw which triggered it.
    result["outerMs"] = sum(result[k + "Ms"] for k in phases[:3])
    result["gatesMs"] = result["outerMs"] - sum(result[k + "Ms"] for k in phases[4:9])
    if "boundDraws" in interval[0]:
        for k in ("boundDraws", "boundRequests", "boundCalls", "boundSlots"):
            result[k] = changes(k)
        if result["boundDraws"]:
            result["queriesPerMaterial"] = result["boundCalls"] / result["boundDraws"]
        if result["boundRequests"]:
            result["queriesSavedPct"] = 100 * (1 - result["boundCalls"] / result["boundRequests"])
    if "plainDraws" in interval[0]:
        # The draws are randomized within each post. Normalize costs per
        # attempt, and check the selection mix before comparing the times.
        for arm in ("plain", "group"):
            draws = changes(arm + "Draws")
            if draws:
                result[arm + "Draws"] = draws
                result[arm + "Us"] = changes(arm + "Ns") / (1000 * draws)
                for key in ("Good", "Surface"):
                    result[arm + key + "Pct"] = 100 * changes(arm + key) / draws
        if result.get("plainUs", 0) and "groupUs" in result:
            result["groupSavedPct"] = 100 * (1 - result["groupUs"] / result["plainUs"])
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    args = parser.parse_args()
    keys = ("game scenes pairs posts samples colorPosts overflow outerMs gatesMs "
            "boundDraws boundRequests boundCalls boundSlots queriesPerMaterial queriesSavedPct").split()
    keys.extend(phase + unit for phase in phases for unit in ("Ms", "N"))
    keys.extend(["ViewportMs", "ViewportN"])
    keys.extend(arm + unit for arm in ("plain", "group")
                for unit in ("Draws", "Us", "GoodPct", "SurfacePct"))
    keys.append("groupSavedPct")
    print("take", *keys, sep="\t")
    for root in args.paths:
        for path in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            result = analyze(read(path), args.start, args.end)
            print(path.stem, *(round(result[k], 4) if k in result else "-" for k in keys), sep="\t")
