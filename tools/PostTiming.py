"""Account for render-owner time in a complete guarded motion-host take.

Per-post means use complete owner intervals. Rates use the full interval
on the XR submission clock, including dropped posts. Scans and new eye
draws issued are separate from display. Command clocks run on a rotating
sample. Within those same posts, sampleMs = sampleScopedMs + sampleCommandMs
+ sampleOtherMs. sampleNestedMs is already in the scoped time. The remaining
time includes original game work, other hooks, waits and scheduler delays.
These wall clocks cannot identify CPU utilization or GPU execution time.
"""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read


GROUPS = {
    "owner": "Post Pulse Capture Control Publish Patch World Observe Bridge",
    "hud": "Hud HudCollect HudRead HudQuads HudLabels HudSubmit HudDispatch",
    "handoff": "Arm Join Retire Seal Signal Poll",
    "pickup": "Launch MapInputs MapImages Gather Animate Worker",
    "present": "Present",
}
PARTS = [name for group in GROUPS.values() for name in group.split()]
DETAILS = {
    "Post": "PostFlush PostYield",
    "Seal": "SealNormals SealEmpty SealStreams SealKey SealComparison SealBlocks SealFence",
    "Animate": "PoseInspect PosePriority PoseLocate PosePack PosePublish",
}


def analyze(rows, start=10, end=26, details=False):
    window = [r for r in rows if start <= r["s"] < end]
    if len(window) < 2 or "pcPosts" not in window[0]:
        raise ValueError("Expected a producer clock interval")
    if any(r.get("failed") for r in window):
        raise ValueError("Renderer failure during interval")
    first, last = window[0], window[-1]

    def delta(name):
        if name not in first or name not in last:
            raise ValueError("Missing producer counter " + name)
        previous = first[name]
        for row in window[1:]:
            if row[name] < previous:
                raise ValueError("Counter reset in " + name)
            previous = row[name]
        return previous - first[name]

    posts, samples = delta("pcPosts"), delta("pcSampled")
    span = delta("pcSpanUs")
    seconds = (last["submit"] - first["submit"]) / 1000
    if not (posts > 0 and 0 <= samples <= posts and span > 0 and seconds > 0):
        raise ValueError("No complete post interval")
    if first.get("coOverflow") is not None and delta("coOverflow"):
        raise ValueError("Partial command sample")
    # Every duration below is exclusive of nested scopes, including
    # callbacks from a different part of the same frame or previous scene.
    cost = {k: delta("pc" + k + "Us") / (1000 * posts) for k in PARTS}
    # The newer simulator splits exclusive clocks. Reassemble their
    # parent for direct comparison with the older recordings. Optional
    # breakdowns are reported separately and never charged twice.
    split = {}
    if any("pc" + part + "Us" in first for part in ("PostService", "PostPickup")):
        for child in ("PostService", "PostPickup"):
            split[child] = delta("pc" + child + "Us") / (1000 * posts)
            cost["Post"] += split[child]
    for parent, names in DETAILS.items():
        children = names.split()
        if any(("pc" + k + "Us") in first for k in children):
            for k in children:
                split[k] = delta("pc" + k + "Us") / (1000 * posts)
                cost[parent] += split[k]
    ms = span / (1000 * posts)
    dropped = delta("pcDropped")
    result = dict(posts=int(posts), dropped=int(dropped), postsHz=(posts + dropped) / seconds,
                  frameMs=ms, sampled=int(samples))
    if "scanCount" in first:
        result["scansHz"] = delta("scanCount") / seconds
    if "piNewN" in first:
        result["newIssuedHz"] = delta("piNewN") / seconds
    for name, parts in GROUPS.items():
        result[name + "TotalMs"] = sum(cost[k] for k in parts.split())
    result["scopedMs"] = sum(cost.values())
    result["outsideMs"] = ms - result["scopedMs"]
    if samples:
        per = 1000 * samples
        result["sampleMs"] = delta("pcSampleSpanUs") / per
        result["sampleScopedMs"] = delta("pcSampleChargedUs") / per
        result["sampleCommandMs"] = delta("pcCommandUs") / per
        result["sampleNestedMs"] = delta("pcNestedUs") / per
        rest = result["sampleMs"] - result["sampleScopedMs"] - result["sampleCommandMs"]
        # Each cumulative microsecond total is rounded separately.
        if rest < -3 / per or result["sampleNestedMs"] > result["sampleScopedMs"] + 2 / per:
            raise ValueError("Overlapping sampled clocks")
        result["sampleOtherMs"] = max(0, rest)
    for name in ("Present", "HudSubmit", "HudLabels", "Launch", "Patch"):
        result[name + "N"] = int(delta("pc" + name + "N"))
    if details:
        for name, duration in split.items():
            result[name + "Ms"] = duration
            result[name + "N"] = int(delta("pc" + name + "N"))
    if "psPackets" in first:
        for key in ("psPackets", "psRequests", "psHits", "psData", "psVb"):
            result[key] = int(delta(key))
        if result["psHits"] > result["psRequests"] or result["psRequests"] > result["psPackets"]:
            raise ValueError("Inconsistent pose pool counts")
        if result["psRequests"]:
            result["psReusePct"] = result["psHits"] * 100 / result["psRequests"]
    if "vsFrames" in first:
        for key in ("vsFrames", "vsRequests", "vsHits", "vsBytes"):
            result[key] = int(delta(key))
        if result["vsHits"] > result["vsRequests"]:
            raise ValueError("Inconsistent constant pool counts")
        if result["vsRequests"]:
            result["vsReusePct"] = result["vsHits"] * 100 / result["vsRequests"]
    if "haTried" in first:
        # Preparation is nested in Hud. Worker CPU time can overlap the
        # game and lead is elapsed time to consumption, not waiting time.
        for k in ("Tried", "Queued", "Busy", "NoView", "Used", "Late", "Miss", "Checked", "Wrong"):
            result["ha" + k] = int(delta("ha" + k))
        if result["haWrong"]:
            raise ValueError("Prepared HUD did not match")
        if result["haUsed"] and result["haChecked"]:
            raise ValueError("Mixed HUD timing and verification")
        hits = result["haUsed"] + result["haChecked"]
        attempts = hits + result["haLate"] + result["haMiss"]
        result["haOfferMs"] = delta("haSubmitNs") / (posts * 1e6)
        result["haCpuMs"] = delta("haCpuNs") / (posts * 1e6)
        if attempts:
            result["haReadyPct"] = 100 * hits / attempts
        if hits:
            result["haLeadMs"] = delta("haLeadNs") / (hits * 1e6)
    for name in PARTS if details else ("HudLabels", "MapInputs", "Gather", "Animate", "Worker",
                                       "Arm", "Seal", "Signal", "Join", "Retire", "Publish", "Patch"):
        result[name + "Ms"] = cost[name]
        if details:
            result[name + "N"] = int(delta("pc" + name + "N"))
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    parser.add_argument("--details", action="store_true", help="include every exclusive clock and call count")
    args = parser.parse_args()
    records = []
    for root in args.paths:
        for path in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            try:
                records.append((path, analyze(read(path), args.start, args.end, args.details)))
            except (ValueError, OSError) as error:
                parser.error(f"{path.name}: {error}")
    keys = dict.fromkeys(key for _, values in records for key in values)
    print("take", *keys, sep="\t")
    for path, values in records:
        print(path.stem, *(round(values[k], 4) if k in values else "-" for k in keys), sep="\t")
