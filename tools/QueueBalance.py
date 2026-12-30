"""Join desktop pacing, stereo throughput, scene age and display deadlines.

Read the three timestamp streams alongside the corresponding simulated
headset trace in one directory. Each line is an entire moving interval.
For experiments with different crowds still match individual seconds with
CompareSceneTiming. Driver waits precede the simulated compositor only.
"""
from argparse import ArgumentParser
from pathlib import Path
from statistics import fmean

import CopyTiming
import DriverCost
from MotionTiming import read, percentile
import PanGateTiming
import PoseArrivalTiming
import PostTiming
import QueueTiming
import SceneTiming


def balance(limit, groups, post, hz, seconds):
    if hz <= 0 or seconds <= 0 or not post["posts"]:
        raise ValueError("Missing observation period")
    if limit not in (0, 1, 17, 28, 30, 53, 81):
        raise ValueError("Unknown pacing command")
    if groups.get("empty") or not groups.get("display") or not groups.get("fresh"):
        raise ValueError("Need a complete world and fresh stereo pairs")
    interval = 1000 / hz
    display = groups["display"]
    waits = [r["wait"] for r in display]
    span = [r["ms"] + r["wait"] for r in display]
    if abs(len(display) - seconds * hz) > max(6, .10 * seconds * hz):
        raise ValueError("Display timestamps do not cover the measurement")
    metrics = dict(limit=limit, stampN=len(display), wait90=percentile(waits, .90),
                   wait99=percentile(waits, .99), lateStart=sum(x > interval for x in waits),
                   overPeriod=sum(x > interval for x in span),
                   freshIssued=len(groups["fresh"])/seconds,
                   repeatIssued=len(groups.get("repeat", []))/seconds)
    if "PostFlushN" in post:
        attempts, sleeps = post["PostFlushN"], post["PostYieldN"]
        if not 0 <= sleeps <= attempts <= post["posts"] or bool(attempts) != bool(limit):
            raise ValueError("Missing or inconsistent paced posts")
        services, pickups = post.get("PostServiceN", 0), post.get("PostPickupN", 0)
        if not 0 <= services <= sleeps or (pickups and not services):
            raise ValueError("Pickup outside a serviced wait")
        if limit < 2 and (sleeps or post["PostYieldMs"] or services or pickups):
            raise ValueError("Unintended game delay")
        metrics.update(flushMs=post["PostFlushMs"],
                       yieldMs=post["PostYieldMs"] + post.get("PostServiceMs", 0),
                       serviceN=services, earlyN=pickups, pickupMs=post.get("PostPickupMs", 0),
                       sleepPct=100*sleeps/post["posts"])
    return metrics


def report(path, start=10, end=26):
    if not path.name.startswith("pace-") or not 6 <= start < end <= 27:
        raise ValueError("Choose a pace file and the interior of the steady period")
    rows = read(path)
    stamps = CopyTiming.read(path.with_name(path.name.replace("pace-", "copytime-", 1)))
    shown = [r for r in rows if start <= r["s"] < end]
    if len(shown) < 2:
        raise ValueError("No steady interval")
    post = PostTiming.analyze(rows, start, end, True)
    driver = DriverCost.analyze(rows, start, end)
    scene = SceneTiming.measure(rows, start, end)
    vx = shown[0]
    if any(any(r[k] != vx[k] for k in ("requestedHz", "w", "h")) for r in shown):
        raise ValueError("Display configuration changed")
    first, last = vx["submit"], shown[-1]["submit"]
    limit, _, groups = QueueTiming.describe(stamps, first, last)
    output = balance(limit, groups, post, vx["requestedHz"], (last-first)/1000)
    steps, stuck, _, _ = PanGateTiming.counts(rows, start, end)
    # Same samples as SceneTiming. The pickup clock measures from a
    # signalled fence, and is absent when completion wasn't signalled.
    pickups = [r["pickup"] for r in shown if r.get("pickup", 0) > 0]
    output.update(gameHz=post["postsHz"], stereoHz=scene["pairs"], sceneHz=scene["scenes"],
                  displayHz=scene["Hz"], longGaps=scene["long"],
                  swaps=driver.get("swapWaits"), swapMs=driver.get("swapMs"),
                  stuck=stuck, steps=steps, pairAge50=scene["pairAge50"], pairAge95=scene["pairAge95"],
                  age50=scene["age50"], age95=scene["age95"], fence=scene["fence"],
                  pickup=fmean(pickups) if pickups else None, decode=scene["decode"], draws=scene["draws"],
                  tileMiB=scene["tileMiB"], posePct=scene["poseCoverage"], breaks=scene["sceneBreaks"],
                  hud=post["hudTotalMs"], inputs=post["MapInputsMs"], animate=post["AnimateMs"],
                  rowPct=post.get("vsReusePct"), poseReuse=post.get("psReusePct"))
    if any(r.get("adTime", 0) > 0 for r in shown):
        output.update(PoseArrivalTiming.observed(shown))
    return output


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    results = []
    for root in args.paths:
        for file in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            try:
                results.append((file, report(file, args.start, args.end)))
            except (ValueError, OSError, KeyError) as err:
                parser.error(f"{file.name}: {err}")
    keys = dict.fromkeys(key for _, stats in results for key in stats)
    print("take", *keys, sep="\t")
    for path, stats in results:
        print(path.stem, *(round(stats[k], 4) if stats.get(k) is not None else "-" for k in keys), sep="\t")
