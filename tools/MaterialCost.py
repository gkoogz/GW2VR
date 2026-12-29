"""Attribute material preparation costs without retaining resource identities.

Use full, uninterrupted, moving intervals. Randomized timings include
polished fallbacks. Fresh-image clocks are nested inside stage. A short
clock overhead subtraction does not correct for scheduling, CPU caches or
extra work between clocks. Costs are estimates on the calling thread.
"""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read

CHILDREN = "Program Alloc Constants Sampler Desc View ViewTail Stage".split()
KINDS = ["Bare", "Full", "Empty", *CHILDREN, "Fresh"]
FRESH = "Cube Shadow Light Normal Atlas Block Read".split()
PUBLISH = "Acquire Copy Release".split()


def analyze(rows, start=10, end=26):
    x = [r for r in rows if start <= r["s"] < end]
    if (len(x) < 2 or x[-1]["s"]-x[0]["s"] < end-start-.10 or
            any(r["failed"] or r["stage"] or not r["projected"] or not r["geometry"] for r in x)):
        raise ValueError("Partial scene interval")

    def delta(k):
        if any(b[k] < a[k] for a, b in zip(x, x[1:])):
            raise ValueError("Discontinuous counter " + k)
        return x[-1][k] - x[0][k]

    n = {k: delta("mt"+k+"N") for k in KINDS}
    ns = {k: delta("mt"+k+"Ns") for k in KINDS}
    full, bare = n["Full"], n["Bare"]
    attempted = full + bare + delta("mtSkipped")
    offered, posts = delta("mtOffered"), delta("pcPosts")
    if (not posts or not offered or min(full, bare) < 100 or
            not .045 < attempted/offered < .080 or not .75 < full/bare < 1.33):
        raise ValueError("Not enough comparable samples")
    if (delta("pcDropped") or n["Empty"] != 4*full or n["Stage"] != n["View"] or
            n["Stage"] != n["ViewTail"] or n["Fresh"] > n["Stage"] or
            ns["Fresh"] > ns["Stage"] or n["Desc"] > n["Sampler"] or
            sum(ns[k] for k in CHILDREN) > ns["Full"]):
        raise ValueError("Inconsistent or overlapping material counters")
    empty = ns["Empty"] / n["Empty"]
    per_post = offered*(full+bare)/attempted/posts
    detail = ns["Full"]/full
    baseline = ns["Bare"]/bare-empty
    out = dict(posts=posts, draws=per_post, bare=bare, full=full, clockNs=empty,
               goodBare=delta("mtBareGood")/bare, goodFull=delta("mtFullGood")/full,
               meanNs=baseline, observedTaxNs=detail-empty-baseline,
               projectedMs=baseline*per_post/1e6)
    for k in [*CHILDREN, "Fresh"]:
        out[k+"Calls"] = n[k]/full
        out[k+"Ms"] = (ns[k]-empty*n[k])*per_post/full/1e6
    out["LookupMs"] = out["StageMs"] - out["FreshMs"]
    out["UnattributedMs"] = out["projectedMs"] - sum(out[k+"Ms"] for k in CHILDREN)
    if "mtFreshSlowN" in x[0]:
        for k in ["Fresh", *FRESH, *PUBLISH]:
            count, elapsed = delta("mt"+k+"N"), delta("mt"+k+"Ns")
            slow, slow_ns = delta("mt"+k+"SlowN"), delta("mt"+k+"SlowNs")
            if (slow>count or slow_ns>elapsed or slow_ns<slow*100000 or
                    (not slow and slow_ns) or (not count and elapsed)):
                raise ValueError("Invalid slow sample totals in " + k)
            ns[k] = elapsed
            out[k+"Ms"] = (elapsed-empty*count)*per_post/full/1e6
            out[k+"Slow"] = slow
            out[k+"SlowMs"] = (slow_ns-empty*slow)*per_post/full/1e6
        if (sum(ns[k] for k in FRESH) > ns["Fresh"] or
                sum(ns[k] for k in PUBLISH) > ns["Light"]+ns["Normal"]+ns["Atlas"]):
            raise ValueError("Overlapping texture preparation clocks")
    return out


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    results = []
    for file in args.files:
        try:
            results.append((file, analyze(read(file), args.start, args.end)))
        except (OSError, ValueError, KeyError) as error:
            parser.error(f"{file.name}: {error}")
    print("take", *results[0][1], sep="\t")
    for file, values in results:
        print(file.stem, *(round(v, 4) for v in values.values()), sep="\t")
