"""Report same-source worker pairs and exact, same-eye sibling footprints.

Input is sibling-NN.tsv, one row per eye. Queued comparisons can finish out
of order and up to four last eyes may be absent at shutdown. A forced pair
is a camera experiment only. These are neither display counts nor timings.
"""
from argparse import ArgumentParser
from collections import Counter
from pathlib import Path

from MotionTiming import percentile


labels = "skip parent compared unavailable camera failed busy missing directions".split()
fields = ("pair scene side width height repeat natural forced selected result clock capture "
          "pose parentPose refreshed skin group normals flags path samePath sameParams sameMask "
          "material nativeZ directions native owners recoveredZ recoveredRGB lit dirtyTiles "
          "commitPx shadePx outsideZ outsideLit outsideOwners outsideRecovery stripPx").split()
post = "postTiles postPx postRingTiles postRingPx postOutsideLit".split()


def read(path):
    with path.open(encoding="ascii") as f:
        columns = f.readline().split()
        if columns not in (fields, fields + post):
            raise ValueError("Expected a numeric sibling audit")
        for n, line in enumerate(f, 2):
            values = list(map(int, line.split()))
            if len(values) != len(columns) or min(values) < 0:
                raise ValueError(f"Malformed row {n}")
            yield dict(zip(columns, values))


def validate(r):
    if r["side"] > 1 or r["result"] >= len(labels) or not r["pair"]:
        raise ValueError("Unknown eye, result or pair")
    if r["result"] != 2:
        return
    n = r["width"] * r["height"]
    if not n or not r["selected"] or not r["repeat"] or r["natural"] + r["forced"] != 1:
        raise ValueError("Compared eye lacks a matching parent")
    native = [r[k] for k in ("material", "nativeZ", "directions")]
    if not max(native) <= r["native"] <= sum(native) or not (
            r["native"] <= r["commitPx"] <= r["shadePx"] <= r["stripPx"] <= n):
        raise ValueError("Invalid native or dilation totals")
    for inside, outside in (("owners", "outsideOwners"), ("lit", "outsideLit"),
                            ("recoveredZ", "outsideZ"), ("recoveredRGB", "outsideRecovery")):
        if not r[outside] <= min(n - r["commitPx"], r[inside]) or r[inside] > n:
            raise ValueError("Invalid outside counts")
    if "postPx" in r:
        tiles = ((r["width"] + 15) // 16) * ((r["height"] + 15) // 16)
        if not (r["postTiles"] <= r["postRingTiles"] <= tiles and r["postPx"] <= r["postRingPx"] <= n
                and r["postOutsideLit"] <= min(r["lit"], n - r["postRingPx"])):
            raise ValueError("Invalid post-recovery footprint")


def analyze(rows):
    grouped, status = {}, Counter()
    for r in rows:
        validate(r)
        eyes = grouped.setdefault(r["pair"], {})
        if r["side"] in eyes:
            raise ValueError("Duplicate eye")
        eyes[r["side"]] = r
        status[labels[r["result"]]] += 1
    if not grouped:
        raise ValueError("No worker pairs")
    totals = Counter()
    compared = []
    for pair in sorted(grouped):
        e = grouped[pair]
        if len(e) != 2:
            totals["incomplete"] += 1
            continue
        left, right = e[0], e[1]
        if any(left[k] != right[k] for k in ("scene", "clock", "capture")):
            raise ValueError("Eyes came from different scenes")
        totals["pairs"] += 1
        if not all(r["repeat"] for r in e.values()):
            continue
        totals["repeat"] += 1
        totals["natural"] += all(r["natural"] for r in e.values())
        totals["sampled"] += all(r["selected"] for r in e.values())
        if not all(r["result"] == 2 for r in e.values()):
            continue
        both = (left, right)
        sums = {k: sum(r[k] for r in both) for k in left}
        sums["pixels"] = sum(r["width"] * r["height"] for r in both)
        sums["poseChanged"] = all(r["pose"] != r["parentPose"] for r in both)
        sums["same"] = all(sums[k] == 2 for k in ("samePath", "sameParams", "sameMask"))
        sums["outside"] = sums["outsideZ"] + sums["outsideLit"]
        compared.append(sums)
    return totals, status, compared


def summarize(pairs):
    stats = dict(n=len(pairs))
    if not pairs:
        return stats
    for k in ("poseChanged", "native", "outsideZ", "outsideLit", "outsideOwners", "outsideRecovery"):
        stats[k] = sum(bool(p[k]) for p in pairs)
    for k in ("samePath", "sameParams", "sameMask"):
        stats[k] = sum(p[k] == 2 for p in pairs)
    areas = ["native", "commitPx", "shadePx", "stripPx"]
    if "postPx" in pairs[0]:
        areas += ["postPx", "postRingPx"]
        stats["postOutsideLit"] = sum(bool(p["postOutsideLit"]) for p in pairs)
        stats["maxPostOutsideLit"] = max(p["postOutsideLit"] for p in pairs)
    for k in areas:
        ratio = [100 * p[k] / p["pixels"] for p in pairs]
        for q in (50, 95):
            stats[k + "Pct" + str(q)] = round(percentile(ratio, q / 100), 4)
    stats["maxOutsideZ"] = max(p["outsideZ"] for p in pairs)
    stats["maxOutsideLit"] = max(p["outsideLit"] for p in pairs)
    return stats


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    args = parser.parse_args()
    for path in args.paths:
        try:
            total, status, compared = analyze(read(path))
        except (ValueError, OSError, KeyError) as exc:
            parser.error(f"{path.name} {exc}")
        print(path.stem, "pairs", dict(total), "eyeRows", dict(status))
        for arm, forced in (("natural", False), ("frozen", True)):
            samples = [p for p in compared if bool(p["forced"]) == forced]
            if not samples:
                continue
            print(arm, "compared", summarize(samples))
            moving = [p for p in samples if p["poseChanged"] and p["native"]]
            print(arm, "pose+pixels", summarize(moving))
            print(arm, "pose+pixels+matchingParamsPathMask", summarize([p for p in moving if p["same"]]))
