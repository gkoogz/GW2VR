"""Read-only provenance checks for a motion-host comparison. No image access."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from IntakeTiming import admissions
from MotionTiming import DISPLAY_RATES, read, report

RIGS = {"frame": (0, 3036, 3036), "compact": (1, 1832, 1920), "tall": (2, 2160, 2400)}


def rig_check(rows, markers, take, scale, size):
    """A marker alone does not show that the simulator picked up this profile."""
    requested = [name for name in RIGS if f"{name}-{take:02}" in markers]
    if len(requested) > 1:
        raise ValueError("Conflicting simulated displays")
    if not requested and "srRig" not in rows[0]:
        return {}  # Preserve support for older recordings.
    name = next(iter(requested), "frame")
    code, w, h = RIGS[name]
    if (size != f"{w*scale//100}x{h*scale//100}" or
            any(row.get("srRig") != code for row in rows)):
        raise ValueError("Wrong simulated display or recommended extent")
    return dict(rig=name)


def display_plan(marks):
    plan = {}
    for mark in marks:
        key, _, number = mark.partition("-")
        if key not in DISPLAY_RATES:
            continue
        if not re.fullmatch(r"0[1-6]", number) or int(number) in plan:
            raise ValueError("Invalid or conflicting headset clock marker")
        plan[int(number)] = DISPLAY_RATES[key]
    if not plan or sorted(plan) != list(range(1, len(plan)+1)):
        raise ValueError("Missing or out-of-sequence headset clock")
    return plan


def scale_plan(marks, declared, count):
    """Check both the declared plan and the individual timing host markers."""
    expected = declared if isinstance(declared, list) else [declared] * count
    if len(expected) != count or any(type(n) is not int or n not in range(50,101,5) for n in expected):
        raise ValueError("Invalid scale plan")
    plan = {}
    for name in marks:
        if not name.startswith("scale"):
            continue
        m = re.fullmatch(r"scale([1-9]\d{1,2})-0([1-6])", name)
        if not m or int(m[2]) > count or int(m[2]) in plan:
            raise ValueError("Invalid or conflicting scale marker")
        plan[int(m[2])] = int(m[1])
    if any(plan.get(i, 60) != n for i,n in enumerate(expected,1)):
        raise ValueError("Scale markers do not match the declared plan")
    return expected


def eye_sizes(data, scales):
    blocks = re.split(r" Timing (?:worker|direct|Depth)\.", data.decode("utf-8", "replace"))[1:]
    if len(blocks) != len(scales):
        raise ValueError("Eye size and timing counts differ")
    sizes = []
    for block, scale in zip(blocks, scales):
        rows = re.findall(r"OpenXR stereo active at (\d+) x (\d+) per eye\. Scale (\d+)%, [^\n]*?Recommended (\d+) x (\d+)\.", block)
        if len(rows) != 1 or block.count("OpenXR stereo active") != 1:
            raise ValueError("Missing or ambiguous eye size")
        w,h,actual,rw,rh = map(int, rows[0])
        if (not 0 < rw <= 16384 or not 0 < rh <= 16384 or actual != scale or
                (w,h) != (rw*scale//100, rh*scale//100) or not w or not h):
            raise ValueError("Eye size inconsistent with the requested scale")
        sizes.append(f"{w}x{h}")
    return sizes


def isolate(data, meta):
    size = meta["previousLogBytes"]
    if not isinstance(size, int) or size < 0 or size > len(data):
        raise ValueError("Log shrank or has no reliable boundary")
    if size and hashlib.sha256(data[:size]).hexdigest() != meta["previousLogSha256"].lower():
        raise ValueError("Log rotated or belongs to another launch")
    return data[size:]


def launch_log(data, meta, previous=None):
    """Accept one saved rollover only with the original pre-launch prefix."""
    if previous is None:
        return isolate(data, meta)
    # host/Log.cpp rotates between complete batches above 5 MiB.
    if (len(previous) <= 5 * 1024 * 1024 or not meta["previousLogBytes"]
            or not previous.endswith(b"\n") or not data):
        raise ValueError("Incomplete log rotation")
    last = previous.rstrip(b"\r\n").rsplit(b"\n", 1)[-1]
    stamp = rb"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3}"
    if not re.match(stamp, last) or not re.match(stamp, data) or last[:23] > data[:23]:
        raise ValueError("Ambiguous log rotation order")
    return isolate(previous, meta) + data


def starts(data, target):
    ready = None
    result = []
    for line in data.decode("utf-8", "replace").splitlines():
        if "Game phase " in line:
            match = re.search(r"Game phase world, .*own link 1, .*map (\d+),", line)
            ready = int(match[1]) if match else None
            if result and ready != target:
                raise ValueError("World changed after timing began")
        if not re.search(r" Timing (?:worker|direct|Depth)\.", line):
            continue
        m = re.search(r"Take (\d+), map (\d+), target (\d+), current 1\.", line)
        if not m or ready != target or tuple(map(int, m.groups())) != (len(result)+1, target, target):
            raise ValueError("Wrong map, stale link or unexpected timing start")
        result.append(line[:23])
    return result


def source_sizes(data, target, expected):
    """Associate the world size reported at capture start with its own take."""
    blocks = re.split(r" Timing (?:worker|direct|Depth)\.", data.decode("utf-8", "replace"))[1:]
    if len(blocks) != expected:
        raise ValueError("Source and timing counts differ")
    if not any("Starting third-person capture" in block for block in blocks):
        return [None] * expected  # Earlier hosts and Depth have no such report.
    result = []
    for block in blocks:
        sizes = re.findall(r"Starting third-person capture on map (\d+)\.[^\n]*?source (\d+) x (\d+)\.", block)
        if len(sizes) != 1 or block.count("Starting third-person capture") != 1:
            raise ValueError("Missing or ambiguous source at capture start")
        map_id, w, h = map(int, sizes[0])
        if map_id != target or not (0 < w <= 16384 and 0 < h <= 16384):
            raise ValueError("Invalid world source")
        result.append(f"{w}x{h}")
    return result


def coverage(rows):
    shown = [r for r in rows if r["projected"]]
    if not shown or any(not 0 <= r["interior"] <= r["outside"] <= 2048 for r in shown):
        raise ValueError("No valid distant-ray coverage grid")
    return dict(sampledRays=len(shown)*2048,
                outsideRays=int(sum(r["outside"] for r in shown)),
                interiorRays=int(sum(r["interior"] for r in shown)),
                edgeFrames=sum(r["outside"] > 0 for r in shown))


def schedule(rows, markers, take):
    """Reject a take timed with the wrong options, even if its marker exists."""
    want = [f"{flag}-{take:02}" in markers for flag in ("surplus", "phasecapture")]
    high = f"highsupply-{take:02}" in markers
    steady = f"sustained-{take:02}" in markers
    display = f"displayrate-{take:02}" in markers
    single = f"singlelead-{take:02}" in markers
    demand = f"ondemand-{take:02}" in markers
    service = int(f"pairspan-{take:02}" in markers) + 2*int(f"workcost-{take:02}" in markers)
    batches = 2*int(f"room2-{take:02}" in markers)+3*int(f"room3-{take:02}" in markers)
    slots = f"slotbudget-{take:02}" in markers
    fence = f"fenceclock-{take:02}" in markers
    glance = f"glance-{take:02}" in markers
    if (high and steady) or ((high or steady) and not want[0]) or (display and not steady):
        raise ValueError("Choose one supply policy with the source guard")
    fields = ("srSurplus", "srPhase", "srOpen", "srOffered", "srStarts")
    if not rows:
        raise ValueError("No rows for scheduling check")
    if not any((*want, single, demand, service, batches, slots, fence, glance)) and not any(k.startswith("sr") for k in rows[0]):
        return {}  # An older recording without the counters.
    deferred = delayed = samples = 0
    previous = (0, 0, 0)
    for row in rows:
        if not all(k in row for k in fields):
            raise ValueError("Missing schedule counters")
        if ([row[f] for f in fields[:2]] != want or row.get("srHigh", 0) != high or
                row.get("srSustained", 0) != steady or row.get("srDisplay", 0) != display or
                row.get("srSingleLead", 0) != single or row.get("srSlotBudget", 0) != slots or
                row.get("srDemand",0) != demand or
                row.get("srService",0) != service or
                row.get("srDepth",0) != batches or row.get("srErrors",0) or
                row.get("srGlance", 0) != glance or row.get("srFenceClock", 0) != fence):
            raise ValueError("Timing policy differs from the recorded trial")
        count = row.get("srDeferred", 0)
        if count < deferred or count != int(count) or (not fence and count):
            raise ValueError("Invalid display deferral count")
        deferred = int(count)
        delays=row.get("srDelayed",0)
        runs=row.get("srWorkSamples",0)
        if runs<samples or runs!=int(runs) or (not service and runs):
            raise ValueError("Invalid pair timing count")
        samples=int(runs)
        if delays<delayed or delays!=int(delays) or (not demand and delays):
            raise ValueError("Invalid producer deferral count")
        delayed=int(delays)
        counts = tuple(row[f] for f in fields[2:])
        if any(x != int(x) or x < prev for x, prev in zip(counts, previous)):
            raise ValueError("Invalid or reset schedule counters")
        if not want[1] and counts[2]:
            raise ValueError("Capture clock changed during a control")
        previous = counts
    # An armed option may spend the whole take below its safety threshold.
    # The counters label offers and scheduled deadlines, never completed frames.
    if service and (service>2 or samples==rows[0].get("srWorkSamples",0)):
        raise ValueError("No verified GPU timing samples")
    if batches>3 or (rows[-1].get("srBatches",0)>rows[0].get("srBatches",0))!=bool(batches):
        raise ValueError("Inconsistent GPU grouping")
    return dict(sourcePolicy=want[0], phasePolicy=want[1], highSupply=high, sustained=steady,
                service=service, serviceRuns=samples,
                displayPolicy=display, singleLead=single, sourceAllowed=int(previous[0]),
                slotBudget=slots, fenceClock=fence, deferredRefreshes=deferred, glance=glance,
                earlyOffers=int(previous[1]), phaseDeadlines=int(previous[2]))


def column_check(rows, markers, take):
    """Verify the selected shader actually ran during the scored turn."""
    enabled = f"columns-{take:02}" in markers
    keys = ("colEnabled", "colRequested", "colIssued")
    if not enabled and not any(k in r for r in rows for k in keys):
        return {}
    previous = (0, 0)
    begin = end = None
    for row in rows:
        if any(k not in row for k in keys) or row["colEnabled"] != enabled:
            raise ValueError("Wrong or missing neutral column policy")
        counts = (row["colRequested"], row["colIssued"])
        if any(c != int(c) or c < p for c, p in zip(counts, previous)):
            raise ValueError("Invalid or reset neutral column counters")
        if counts[1] > counts[0] or (not enabled and any(counts)):
            raise ValueError("Unexpected neutral column dispatch")
        if 10 <= row["s"] < 26:
            if begin is None:
                begin = counts
            end = counts
        previous = counts
    if begin is None or (enabled and end[1] <= begin[1]):
        raise ValueError("No cooperative lighting sample in turn")
    return dict(columnPolicy=enabled, columnRequests=int(end[0]-begin[0]),
                columnDispatches=int(end[1]-begin[1]))


def intake_check(rows, markers, take):
    """Account for extra starts even when two game frames fit in one refresh."""
    enabled = f"second-{take:02}" in markers
    if not enabled and not any("inExtra" in r for r in rows):
        return {}
    n = admissions([r for r in rows if 10 <= r["s"] < 26])
    if not enabled and n["inExtra"]:
        raise ValueError("Unexpected retry during a control")
    return dict(secondChance=enabled, markerCandidates=n["inPossible"],
                extraStarts=n["inExtra"], refusedStarts=n["inRefused"],
                busyStarts=n["inBusy"])


def build_check(rows, markers, take):
    """Confirm the turn pause and worker budget actually used by this take."""
    def flag(name):
        return f"{name}-{take:02}" in markers

    fit = flag("fitbuild")
    budgets = [ms for mark, ms in (("closebuild", 3), ("nearbuild", 5), ("widebuild", 7))
               if flag(mark)]
    if (len(budgets) > 1 or (fit and budgets not in ([5], [7])) or
            (not fit and budgets == [7])):
        raise ValueError("Invalid worker budget plan")
    required = {"inSettleMs": 500 if flag("turnrest") else 250,
                "marginMs": budgets[0] if budgets else 0}
    if not rows:
        raise ValueError("No rows for worker timing check")
    # Preserve old captures that predate these diagnostics. Neither missing
    # telemetry nor a missing marker can substantiate a treatment.
    if not (budgets or flag("turnrest") or
            any(k in r for r in rows for k in (*required, "fitBuild"))):
        return {}
    if fit or any("fitBuild" in r for r in rows):
        required["fitBuild"] = int(fit)
    for row in rows:
        if any(row.get(k) != v for k, v in required.items()):
            raise ValueError("Worker timing differs from the recorded trial")
    return required


def actor_check(rows):
    """Animation inputs seen in both eyes and missing combined-mesh timestamps.

    A group needs streamed and non-streamed pieces to produce a timestamp.
    Candidate input counts never certify which actor or pixels were visible.
    """
    draws = [r for r in rows if 10 <= r["s"] < 26 and r["projected"] and r["fresh"]]
    if not draws or not all(k in draws[0] for k in ("adTick", "adRendered", "adPlayerSplit")):
        return {}
    if not any(r["adTick"] for r in draws):
        return {}
    missing = [r for r in draws if not r["pose"]]
    return dict(actorPairs=len(draws), ungroupedPairs=len(missing),
                ungroupedWithSubmissions=sum(r["adRendered"]>0 for r in missing),
                minActorSubmissions=int(min(r["adRendered"] for r in draws)),
                splitActorPairs=sum(r["adPlayerSplit"]>0 for r in draws),
                sceneRewinds=sum(a["scene"]>b["scene"] for a, b in zip(draws,draws[1:])),
                skippedSceneIds=int(sum(max(0,b["scene"]-a["scene"]-1) for a,b in zip(draws,draws[1:]))))


def verify(directory, requested_sizes=None, *, analyze=None):
    meta = json.loads((directory / "Run.json").read_text(encoding="utf-8-sig"))
    if (not re.fullmatch("[0-9a-fA-F]{40}", meta["revision"]) or
        any(not re.fullmatch("[0-9a-fA-F]{64}", meta[key]) for key in
            ("simSha256", "installedSha256", "buildConfigSha256"))):
        raise ValueError("Missing or malformed build identity")
    target = meta["requestedMap"]
    if not target or int((directory / "target-map.txt").read_text()) != target:
        raise ValueError("Missing or mismatched destination")
    rolled = directory / "GW2VR.1.log"
    tail = launch_log((directory / "GW2VR.log").read_bytes(), meta,
                      rolled.read_bytes() if rolled.is_file() else None)
    if tail != (directory / "ThisSession.log").read_bytes():
        raise ValueError("Session log differs from the recorded suffix")
    times = starts(tail, target)
    sources = source_sizes(tail, target, len(times))
    if requested_sizes is not None and sources != requested_sizes:
        raise ValueError("Recorded world dimensions differ from the sampling plan")
    marks = meta["markers"]
    for name in marks:
        item = "at-position" if name == "wait-position" else name
        if not re.fullmatch(r"[a-z][a-z0-9-]*", item) or not (directory / item).is_file():
            raise ValueError("Missing marker")
    plan = display_plan(marks)
    expected = len(plan)
    scales = scale_plan(marks, meta["scalePercent"], expected)
    eyes = eye_sizes(tail, scales)
    paths = sorted(directory.glob("pace-*.tsv"))
    if not 1 <= expected <= 6 or expected != len(paths) or expected != len(times):
        raise ValueError("Timing file and start counts do not match the headset clock plan")
    results = []
    seen = set()
    for i, (path, at) in enumerate(zip(paths, times), 1):
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if path.name != f"pace-{i:02}.tsv" or digest in seen:
            raise ValueError("Duplicate or out-of-sequence take")
        seen.add(digest)
        data = read(path)
        rows = [r for r in data if 4 <= r["s"] < 30]
        summary = report(data, 4, 30, pan=True)
        if rows[0]["s"] > 4.1 or rows[-1]["s"] < 29.9:
            raise ValueError("The settled window is incomplete")
        if summary[:3] != ("worker" if "worker" in marks else "direct", eyes[i-1], plan[i]):
            raise ValueError("Wrong mode, resolution or display rate")
        for order, code in (("crossa", 1), ("crossb", 2)):
            if f"{order}-{i:02}" in marks and any(r["sfCross"] != code for r in rows):
                raise ValueError("Wrong timing order")
        turns = [r for r in rows if 10 <= r["s"] < 25 and r["projected"]]
        if len(turns) < 2:
            raise ValueError("No center interval")
        # A busy game may advance two IDs between submissions. Report the
        # actual deltas separately from how many changes the display saw.
        adjacent = list(zip(rows, rows[1:]))
        steps = [b["source"] - a["source"] for a, b in adjacent]
        seconds = (rows[-1]["submit"] - rows[0]["submit"]) * .001
        if any(step < 0 for step in steps):
            raise ValueError("Source sequence moved backward")
        results.append(dict(file=path.name, started=at, sha256=digest, sourceAtStart=sources[i-1],
                            rendering=summary[0], eyeSize=eyes[i-1], scalePercent=scales[i-1],
                            requestedHz=plan[i], displayHz=float(summary[5]), long=summary[7],
                            missed=summary[4], observedSourceHz=float(summary[8]),
                            advancedSourceHz=round(sum(steps)/seconds, 2),
                            pairsHz=float(summary[9]) if summary[0]=="worker" else None, scenesHz=float(summary[10]),
                            wallSamples=sum(int(r["panGate"]) & 16 != 0 for r in turns),
                            clearedSamples=sum(int(r["panGate"]) & 32768 != 0 for r in turns),
                            turnSamples=len(turns), moving=summary[-6], held=summary[-5],
                            panStep=float(summary[-4]), panP95=float(summary[-3]),
                            panError=float(summary[-2]), **coverage(rows), **schedule(rows, marks, i),
                            **rig_check(rows, marks, i, scales[i-1], eyes[i-1]),
                            **column_check(rows, marks, i), **intake_check(rows, marks, i),
                            **build_check(rows, marks, i), **actor_check(rows)))
        if analyze is not None:
            results[-1]["timing"] = analyze(path, data, results[-1])
    return dict(revision=meta["revision"], binary=meta["simSha256"],
                map=target, takes=results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--sources", nargs="+", metavar="WxH",
                        help="Require these actual world dimensions, one per take, in order")
    args = parser.parse_args()
    print(json.dumps(verify(args.directory, args.sources), indent=2))
