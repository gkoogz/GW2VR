"""Measure time in explicit driver submissions separately from pair latency."""
from argparse import ArgumentParser
from math import isfinite
from pathlib import Path

from MotionTiming import read


def analyze(rows, start=10, end=26):
    x = [r for r in rows if start <= r["s"] < end]
    if (len(x)<2 or x[-1]["s"]-x[0]["s"] < end-start-.1 or
            x[0]["sfMode"] not in (0, 1, 2, 3, 4, 5, 6) or
            any(b["s"] <= a["s"] or b["submit"] <= a["submit"] for a,b in zip(x, x[1:])) or
            any(r["failed"] or r["stage"] or not r["projected"] or not r["geometry"]
                or not r["thread"] or r["sfMode"] != x[0]["sfMode"] for r in x)):
        raise ValueError("Interrupted world timing")

    def delta(k):
        if (any(not isfinite(a[k]) or a[k] < 0 for a in x) or
                any(b[k] < a[k] for a, b in zip(x, x[1:]))):
            raise ValueError("Counter reset in " + k)
        return x[-1][k] - x[0][k]

    pairs, calls = delta("sfPairs"), delta("sfCalls")
    periods, posts = delta("prPeriods"), delta("pcPosts")
    marks, guard = delta("sfMarks"), delta("sfGuard")
    mode = x[0]["sfMode"]
    if (min(pairs, posts) < 1 or (not periods and not x[0].get("tlMode",0)) or guard > pairs or calls > marks or
            (not mode and calls != marks) or delta("pcDropped")):
        raise ValueError("Inconsistent world timing")
    seconds = (x[-1]["submit"] - x[0]["submit"])/1000
    if not isfinite(seconds) or seconds <= 0:
        raise ValueError("No elapsed time")
    out = dict(mode=mode, pairs=pairs, guarded=guard, marks=marks/pairs, calls=calls/pairs,
               flushMs=delta("sfUs")/pairs/1000, posts=posts/seconds, submitted=pairs/seconds,
               inputMs=(delta("pcMapInputsUs")+delta("pcGatherUs"))/posts/1000,
               mapsMs=delta("pcMapImagesUs")/posts/1000,
               labelMs=delta("pcHudLabelsUs")/posts/1000)
    # PairRoom excludes periods that began before completion of their
    # predecessor. Report that subset separately from the entire timeline.
    out["serialN"] = periods
    for phase in ("Total", "Submit", "Flight", "Idle"):
        out["serial"+phase+"Ms"] = delta("pr"+phase+"Us")/periods/1000 if periods else None
    if "tlMode" in x[0]:
        lane = x[0]["tlMode"]
        if (lane not in (0,1,2,3) or any(r["tlMode"] != lane for r in x) or
                (lane and any(not r["tlInit"] or r["tlUnsupported"] for r in x))):
            raise ValueError("Timeline was unavailable or changed mode")
        out["timeline"] = lane
        for k in ("Sent","Proven","PriorLeft","Overlap","Blocked","Late","Backoff"):
            out[k] = delta("tl"+k)
        if (not out["Sent"] or not delta("tlIntervals") or
                (lane and abs(out["Sent"]-out["Proven"])>2) or
                (not lane and out["Proven"]) or (lane<2 and out["Overlap"]) or
                out["Overlap"]>out["Sent"]):
            raise ValueError("Inconsistent timeline")
        out["cycleMs"] = delta("tlCycleUs")/delta("tlIntervals")/1000
        out["issueMs"] = delta("tlSubmittedUs")/out["Sent"]/1000
        out["workerObservedMs"] = delta("tlObservedUs")/out["Proven"]/1000 if out["Proven"] else None
    if "lsCopied" in x[0]:
        for k in ("Copied","Shared","Detached"):
            out[k] = delta("ls"+k)
    if "tlRequested" in x[0]:
        actual = x[0]["tlApplied"]
        if (actual not in (0, 2, 4) or
                any(r["tlRequested"] != actual or r["tlApplied"] != actual for r in x)):
            raise ValueError("World priority unavailable or unstable")
        out["priority"] = actual
        out["swapWaits"] = delta("tlSwapWaits")
        out["swapMs"] = delta("tlSwapUs")/1000
        if "tlPreparing" in x[0]:
            count, done, delay = (delta(k) for k in ("tlPreparing","tlRetired","tlWaitUs"))
            if done > count or (count and (out.get("timeline") != 2 or abs(count-out["Overlap"]) > 2)):
                raise ValueError("Invalid preparation counters")
            out.update(prepared=count, retiredBeforeDraw=done, waitBeforeDrawMs=delay/max(1,count)/1000)
    for family in ("New", "Again"):
        n = delta("pi"+family+"N")
        out[family+"N"] = n
        for step in ("Prepare", "Left", "Right", "Flush"):
            elapsed = delta("pi"+family+step+"Us")
            if not n and elapsed:
                raise ValueError("Times without any " + family + " pairs")
            out[family+step] = elapsed/n/1000 if n else 0.
    for k in ("Fused","Rows","Skipped","Busy","Retries","Cancelled"):
        out[k] = delta("ib"+k)
    return out


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    results = []
    for root in args.paths:
        for file in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            try:
                results.append((file, analyze(read(file), args.start, args.end)))
            except (ValueError, KeyError, OSError) as error:
                parser.error(f"{file.name}: {error}")
    if not results:
        parser.error("No motion timing files")
    print("take", *results[0][1], sep="\t")
    for file, values in results:
        print(file.stem, *(round(v,4) if v is not None else "-" for v in values.values()), sep="\t")
