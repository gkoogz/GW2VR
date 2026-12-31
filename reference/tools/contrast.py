"""Read one *closed* stock/blank ABBA directory. Emit path-free JSON to stdout.

Usage: python -B contrast.py <closed-directory>
No lab API, image access, capture, restore, writer, or imports from the receipt.
Exit 0 for a completed screen, 2 for refused evidence. Read 'timingDecision'.
"""
import bisect
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import re
import stat
from statistics import fmean, median
import subprocess
import sys
from types import ModuleType, SimpleNamespace

sys.dont_write_bytecode = True
BASELINE = "1f54beb65b37309e134f6fb4b8daa6fb43e720fc"
# The readers are pure Python. Never import Bench, BenchRun or BenchLab.
# Load the local checkout only if the normalized bytes match B, otherwise
# read the exact pinned blob. Neither path loads modules from a take.
READERS = {
    "MotionTiming": "45d399a56eb121ecac4967d5ea3a64834c49d91d3efc67d1f05d45634e1c1069",
    "IntakeTiming": "b9f9f40a8920d76adcb132475c4fdd15ab73b07066bdaf30549a4ec4b4f2e871",
    "CopyTiming": "3e17b33d637d8bb84e5a19fba2a509dfec055271a7c07ceb23db1e03b6bde642",
    "QueueTiming": "9d1cd8c60d5fba20a4627a8cf72af6cb962e9de0b798d34ac2153860e4d04fa8",
    "StereoCycle": "50074425a769d933b7b410d91d0064e25e36415bbf775705af7d5db5e8fd7040",
    "SceneDelivery": "4274f957e4fa75e299d2104dd4e298b885bb6b2ef572228e1b8b04366bd9d99b",
    "PoseArrivalTiming": "5d04f8cd43724c43c08bf494794ec1728cc418a51397634a827ae477b3fc5659",
    "SessionEvidence": "761b695848ee9fbb4674bfbb3eef931a0d323b099fcbf5211cd22a73cbdf6d70",
    "BenchPlan": "b049ca3858983bf04f42fa916a52204533faa0dc183a0ef8748dde3ff9d1790a",
    "BenchScore": "3e4c37e633d0d5049bee41a484d6338c49e29b3867c878ddcf164522de4b3851",
    "BenchReport": "33d849419d281b66ba961c48b9b78a9beff7b2e36740ef54f33bf591f01c209b",
}


class Refusal(Exception):
    pass


def require(value, why):
    if not value:
        raise Refusal(why)


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def readers():
    root = Path(__file__).resolve().parents[2]
    exports = SimpleNamespace()
    prior = {k: sys.modules.get(k) for k in READERS}
    try:
        for name, expected in READERS.items():
            item = "tools/" + name + ".py"
            src = (root/item).read_bytes().replace(b"\r\n", b"\n")
            if digest(src) != expected:
                src = subprocess.check_output(
                    ["git", "--no-optional-locks", "--no-replace-objects", "-C", str(root),
                     "cat-file", "blob", BASELINE + ":" + item],
                    stderr=subprocess.DEVNULL).replace(b"\r\n", b"\n")
            require(digest(src) == expected, "B reader digest mismatch")
            module = sys.modules[name] = ModuleType(name)
            exec(compile(src, item, "exec"), module.__dict__)
            setattr(exports, name, module)
    finally:
        for name, old in prior.items():
            if old is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = old
    return exports


def unique(pairs):
    obj = dict(pairs)
    require(len(obj) == len(pairs), "duplicate JSON keys")
    return obj


def document(path):
    obj = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)
    json.dumps(obj, allow_nan=False)
    require(type(obj) is dict, "expected a receipt object")
    return obj


def exact(a, b):
    return json.dumps(a, sort_keys=True) == json.dumps(b, sort_keys=True)


def covers(got, want):
    # A newer writer can add fields. It cannot change or omit B evidence.
    if type(want) is dict:
        return type(got) is dict and all(k in got and covers(got[k], v) for k, v in want.items())
    if type(want) is list:
        return type(got) is list and len(got) == len(want) and all(map(covers, got, want))
    return type(got) is type(want) and got == want


def snapshot(folder):
    def plain(path, directory=False):
        info = path.lstat()
        ok = stat.S_ISDIR if directory else stat.S_ISREG
        require(ok(info.st_mode) and not (getattr(info, "st_file_attributes", 0) & 1024),
                "unexpected directory, link or reparse point")
        return info.st_dev, info.st_ino, info.st_mtime_ns, info.st_size

    for path in (folder, *folder.parents):
        plain(path, True)
    # Closed first. Do not parse any unclosed traces or scan recursively.
    for name in ("closed.json", "Run.json", "restored.json"):
        require((folder/name).is_file(), "incomplete closure or restore")
        require(0 < plain(folder/name)[-1] <= 262144, "closure file size")
    seen = {}
    for child in folder.iterdir():
        require(len(seen) < 128, "unexpected file count")
        seen[child.name] = plain(child)
    return seen


def identity(folder, files, plan):
    meta, closed, restored = [document(folder/x) for x in ("Run.json", "closed.json", "restored.json")]
    require(exact(meta, closed) and meta["id"] == folder.name, "Run, closure or directory ID disagree")
    require(meta["requestedMap"] == 1043 and meta["trial"]["requestedMap"] == 1043, "wrong map")
    require(not meta.get("playerProbe") and exact(meta["trial"], plan) and
            all(exact(meta[k], plan[k]) for k in ("markers", "scalePercent")),
            "requires blank-only, strict fixed frame:90:100, glance, ABBA")
    mib = 1 << 20
    caps = {name: 0 for name in plan["markers"]}
    caps.update({"Run.json": mib, "closed.json": mib, "restored.json": mib,
                 "score.json": mib, "target-map.txt": 32, "ThisSession.log": 16*mib,
                 "GW2VR.log": 8*mib})
    # FakeXR.cpp appends an accounting pair on each xrDestroySession.
    # For a strict one-slot trial each take must have retired every image.
    require("display.tsv" in files and 0 < files["display.tsv"][-1] <= 1024,
            "missing or oversized display receipt")
    caps["display.tsv"] = 1024
    display = (folder/"display.tsv").read_text("ascii").splitlines()
    require(len(display) == 8, "unexpected display session count")
    for title, line in zip(display[0::2],display[1::2]):
        require(title == "submitted retired peak waits totalMs maxMs" and
                re.fullmatch(r"([1-9]\d{0,4}) \1 1 0 0\.0000 0\.0000",line),
                "missing retirement or non-strict display state")
    if "GW2VR.1.log" in files:
        caps["GW2VR.1.log"] = 8*mib
    for i in range(1, 5):
        caps[f"pace-{i:02}.tsv"] = 20*mib
        caps[f"copytime-{i:02}.tsv"] = 4*mib
    claims = {key: 32 for key in files if re.fullmatch(r"run-[1-9][0-9]{0,11}\.claimed", key)}
    caps.update(claims)
    require(len(claims) == 4 and not ({"run.once", "run.staging", "stop"} & files.keys()),
            "pending, stopped or incomplete requests")
    require("score.json" in files, "missing closed score, preserve the partial evidence")
    require(files.keys() == caps.keys(), "missing receipt, extra file or unplanned marker")
    require(all((0 < files[n][-1] <= cap if cap else files[n][-1] == 0) for n, cap in caps.items()),
            "unexpected file size or nonempty control")
    require(sum(v[-1] for v in files.values()) <= plan["maxBytes"], "plan byte ceiling exceeded")
    require(all((folder/n).read_text("ascii").strip() == n[4:-8] for n in claims),
            "one-use claim does not match its stamp")
    require((folder/"target-map.txt").read_text("ascii").strip() == "1043", "wrong target map")
    env, kept = meta["environment"], meta["files"]
    ids = ("worktreeHash", "simSha256", "installedSha256", "buildConfigSha256", "previousLogSha256")
    env_ids = ("proxySha256", "settingsSha256", "graphicsSha256")
    require(re.fullmatch(r"[\da-fA-F]{40}", meta["revision"]) and
            all(re.fullmatch(r"[\da-fA-F]{64}", val) for val in
                [*(meta[k] for k in ids), *(env[k] for k in env_ids), *kept.values()]),
            "missing or invalid host, game, settings or worktree identity")
    require(kept["GW2VR.dll"] == meta["installedSha256"] == restored["player"] and
            meta["simSha256"] != restored["player"], "unverified player restore")
    require(env["settingsSha256"] == kept["settings.ini"] and restored["preferences"] == [],
            "settings or saved preferences changed")
    require(restored["graphicsUnchanged"] is True, "game graphics changed")
    require(env["gameBuild"] > 0 and env["adapters"] and restored["desktopUnchanged"] is True and
            exact(env["adapters"], restored["adaptersAfter"]), "desktop, driver or adapter changed")
    for state, reserve in ((meta["before"], plan["maxBytes"]), (restored["after"], 0)):
        require(state["reserve"] == reserve and state["retained"] >= 0 and
                0 <= state["bytes"] < 100_000_000_000-reserve and
                state["free"]["D:"] >= 100*(1 << 30)+reserve and
                all(state["free"][k] > 0 for k in ("C:", "D:", "F:")), "storage receipt outside guard")
    suffix = (folder/"ThisSession.log").read_text(encoding="utf-8", errors="replace")
    require(suffix.count(" Timing worker.") == 4 and
            not any(x in suffix for x in ("[ERROR]", "Timing stopped.", "recorder inactive")),
            "unexpected host, stop or error")
    return dict(revision=meta["revision"], **{key: meta[key] for key in ids[:-1]},
                environmentSha256=digest(json.dumps(env, sort_keys=True).encode()),
                receiptSha256=digest((folder/"Run.json").read_bytes()))

# A comparable second is defined by BenchReport. The additional minimum
# support for the direct-cost screen is an explicit triage convention.
SUPPORT = 20
JOB_FIELDS = "eye id issued start end seen copies bytes vertices poses fallback duplicates pages twice known immutable immutableBytes aliases aliasBytes finished handed shift kind limit offers released lateUs flushUs".split()
EXTRA = "hudN hudProgram hudW hudH hudSceneW hudSceneH hudFlags hudHistory hudLayout stageSample stageMarks".split()
DISPLAY = ("scenesHz gameHz displayHz pairsHz first50 first95 hold99 missed missedPct "
           "gpuLatePct gpuSlack05 gpuWait95 split actors posePct slowPct skips pan95 "
           "insidePct outsidePct pauses blankSeconds traceUs95").split()
WINDOW = range(4, 29)


def stats(rows, B):
    spans = [j["end"]-j["start"] for j in rows]
    return dict(n=len(spans), meanMs=fmean(spans) if spans else None,
                p50Ms=median(spans) if spans else None,
                p95Ms=B.MotionTiming.percentile(spans, .95) if spans else None)


def band(jobs, eye, lo, hi, B):
    # Use each stamp's own card minus QPC offset, never the next job or
    # the fastest observed issue. Include possible straddlers and guards.
    series = sorted((j for j in jobs if j["eye"] == eye), key=lambda j: j["issued"])
    issues = [j["issued"] for j in series]
    i = bisect.bisect_right(issues, lo-1) - 1
    k = bisect.bisect_right(issues, hi+1)
    require(0 <= i < k < len(series), "incomplete game, display or worker stream")
    while i and series[i-1]["seen"] >= lo-1:
        i -= 1
    check = series[i:k+1]
    for j in check:
        B.QueueTiming.metrics(j)
        j["q0"], j["q1"] = j["start"]-j["shift"], j["end"]-j["shift"]
    require(check[0]["q0"] <= lo and check[-1]["q1"] >= hi,
            "game, display or worker GPU stamps do not bracket score")
    require(all(y["id"] == x["id"]+1 and y["issued"] > x["issued"] and
                y["start"] >= x["end"] for x, y in zip(check, check[1:])),
            "missing, reordered or overlapping same-stream jobs")
    return check


def exposure(rows, data, jobs, take):
    arm, t = take["arm"], take["timing"]
    fixed = dict(requestedHz=90, workerWidth=3036, fixedPixels=1, halfPixels=0,
                 stage=0, thread=1, geometry=1, projected=1, failed=0, w=3036, h=3036,
                 newOnly=0, captureOnly=0, freePair=0, quietWait=0, sfExperiment=6, sfCross=0,
                 srSingleLead=0, srSlotBudget=0, srDemand=0, srGlance=1, srFenceClock=1,
                 srRig=0, srSustained=1, srDisplay=1, srPhase=1, srSurplus=1)
    require(all(all(r.get(k) == v for k, v in fixed.items()) for r in rows),
            "wrong eye, display, pacing, schedule or worker flags")
    require(t["focusVerified"] is True, "foreground scheduling interrupted or unobserved")
    require(take["sourceAtStart"] == "2560x1440" and take["eyeSize"] == "3036x3036",
            "wrong native source or eye size")
    require(take["budgetMiB"] and take["budgetMiB"] > 0, "missing adapter budget")
    require(all(r["hbEnable"] == int(arm == "B") and not r["hbFallback"] and
                0 <= r["hbUsed"] == int(r["hbUsed"]) and
                (arm == "B" or not r["hbUsed"]) for r in data), "HUD fallback, mixed or stale arm")
    require(all(a["hbUsed"] <= b["hbUsed"] for a, b in zip(data, data[1:])), "HUD counter reset")
    require(all(a["s"] < b["s"] for a, b in zip(rows, rows[1:])), "sample clock stopped or reversed")
    proof = [k for k in data[0] if k.startswith("hp")]
    require(all(not r[k] for k in proof for r in data), "proof contaminated timing")
    require(all(not any(j[k] for k in ("limit", "twice", "duplicates", "offers", "released",
                                       "lateUs", "flushUs")) for j in jobs), "pacing or duplicate work")
    used = Counter()
    for a, b in zip(rows, rows[1:]):
        used[int(b["s"])] += int(b["hbUsed"]-a["hbUsed"])
    require(sum(used.values()) == t["hudTrial"] and (sum(used.values()) > 0) == (arm == "B"),
            "missing scored blank dispatch")
    return [used[s] for s in WINDOW]


def job_tags(jobs, arm):
    tags = all(k in jobs[0] for k in EXTRA)
    require(tags or not set(EXTRA).intersection(jobs[0]), "partial job telemetry")
    if not tags:
        return False
    for j in jobs:
        require(j["stageSample"] in (0, 1) and 0 <= j["stageMarks"] <= 64*j["stageSample"]
                and (j["eye"] == 2 or not j["stageSample"]), "invalid worker sampling tag")
        if not j["hudN"]:
            require(not any(j[k] for k in EXTRA[:9]), "HUD metadata without a dispatch")
            continue
        require(j["eye"] == 0 and j["hudN"] == 1 and j["hudProgram"] == (2 if arm == "B" else 1),
                "ambiguous HUD job, wrong program or proof contamination")
        require((j["hudW"], j["hudH"], j["hudSceneW"], j["hudSceneH"]) == (2560, 1440)*2
                and j["hudFlags"] & 1 and j["hudFlags"] & 64 and j["hudFlags"] & 128,
                "scaled, resized or incompatible HUD input")
        bits = j["hudFlags"]
        require((bits >> 8) <= j["hudW"] and (bits >> 8) % 256 == 0 and
                (not ((bits >> 8) or (bits & 16)) or bits & 8), "invalid HUD name-pass tag")
        code = j["hudLayout"]
        require(j["hudHistory"] in (0, 1) and (code in (0, 3) or
                (0 < code < 32 and code & 3 in (1, 2))), "invalid HUD layout provenance")
    return True


def take_detail(folder, take, B):
    path = folder/take["file"]
    trace = path.with_name(path.name.replace("pace-", "copytime-"))
    with trace.open(encoding="ascii") as src:
        header = src.readline().split()
    require(header in (JOB_FIELDS, JOB_FIELDS + EXTRA), "unknown or repeated job columns")
    data, jobs = B.MotionTiming.read(path), B.CopyTiming.read(trace)
    require(0 < len(jobs) <= 12288, "job count outside trace capacity")
    rows = [r for r in data if 4 <= r["s"] < 29]
    use = exposure(rows, data, jobs, take)
    require(digest(path.read_bytes()) == take["sha256"] and
            digest(trace.read_bytes()) == take["timing"]["jobsSha256"], "input changed during scoring")
    t = take["timing"]
    submits = [r["submit"] for r in rows]
    lo, hi = submits[0], submits[-1]
    game, display, world = [band(jobs, i, lo, hi, B) for i in range(3)]
    selected = [j for j in display if lo < j["issued"] <= hi]
    # BenchScore already established an exact 1:1 issue-to-refresh ownership.
    require(len(selected) == len(rows)-1 and t["calibrated"], "unverified display alignment")
    late = sum(j["q1"] > r["predict"] for j, r in zip(selected, rows[1:]))
    missed = t["missed"]
    shares = dict(gpuLatePct=100*late/len(selected), missedPct=100*missed/(missed+len(selected)))
    require(all(round(v, 4) == t[k] for k, v in shares.items()), "clock or score mismatch")
    complete = lambda j: lo <= j["q0"] and j["q1"] <= hi
    picture = [j for j in game if complete(j)]
    pairs = [j for j in world if complete(j)]
    require(picture and pairs and all(j["kind"] in (1, 2) for j in world), "empty or missing GPU work")
    tagged = job_tags([j for j in game+display+world if complete(j) or lo < j["issued"] <= hi], take["arm"])
    occupied = B.CopyTiming.merge((j["q0"], j["q1"]) for j in display+world)
    ends = [b for _, b in occupied]

    def alone(j, pad=0):
        k = bisect.bisect_right(ends, j["q0"]-pad)
        return k == len(ends) or occupied[k][0] >= j["q1"]+pad

    def second(j):
        return int(rows[bisect.bisect_right(submits, j["q0"])-1]["s"])

    def category(j):
        return "world" if j["vertices"] else "animation" if j["poses"] else "other"

    isolated = [j for j in picture if alone(j)]
    confirmed = [j for j in picture if tagged and j["hudN"]]
    # hbUsed is read after a submit and before the following submit.
    # Exclude both uncertain boundaries when checking the lower bound.
    # Unstamped game starts can still leave more hbUsed than attributed.
    if tagged and take["arm"] == "B":
        inside = sum(j["hudN"] for j in game if submits[1] < j["issued"] and j["finished"] <= hi)
        require(t["hudTrial"] >= inside, "blank counter below confirmed interior dispatches")
    ordinary = [j for j in confirmed if j["hudLayout"] & 3 == 1]
    clean = [j for j in ordinary if alone(j)]
    # Key by *this* job, never by the most recent layout at a display.
    groups = defaultdict(list)
    for j in clean:
        key = (second(j), category(j), j["hudFlags"], j["hudHistory"], j["hudLayout"])
        groups[key].append((j["end"]-j["start"], alone(j, .8)))
    def subset(predicate):
        return stats([j for j in pairs if predicate(j)], B)
    sampled = None if not tagged else dict(
        sampled=subset(lambda j: j["stageSample"]),
        unsampled=subset(lambda j: not j["stageSample"]),
        withoutStageMarks=sum(j["stageSample"] and not j["stageMarks"] for j in pairs))
    result = dict(arm=take["arm"], paceSha256=take["sha256"], jobsSha256=t["jobsSha256"],
        metrics={k: t[k] for k in DISPLAY}, motion=t["motion"], poseClock=t["poseClock"],
        adapterMiB=take["adapterMiB"], minimumBudgetMiB=take["budgetMiB"],
        overBudget=t["overBudget"], lateJobs=late, displayIntervals=len(selected),
        exactShares=shares, tagged=tagged, blankDispatches=t["hudTrial"], dispatchBySecond=use,
        usedSeconds=sum(x > 0 for x in use), issuedGame=sum(lo < j["issued"] <= hi for j in game),
        completeGame=len(picture), noKnownOverlap=stats(isolated, B),
        taggedDispatches=len(confirmed) if tagged else None,
        dispatchCoveragePct=100*len(confirmed)/len(picture) if tagged else None,
        ordinaryCoveragePct=100*len(ordinary)/len(picture) if tagged else None,
        layoutCounts=(dict(Counter(("unknown", "nonmodal", "modal", "rejected")[j["hudLayout"] & 3]
                                   for j in confirmed)) if tagged else None),
        ordinarySeconds=len({second(j) for j in ordinary}), clean=stats(clean, B),
        cleanByGameClass=dict(Counter(map(category, clean))), world=stats(pairs, B),
        fresh=subset(lambda j: j["kind"] == 2), repeat=subset(lambda j: j["kind"] == 1),
        stageSplit=sampled)
    return result, groups

def matching(a, b, B):
    left, right = a["workload"], b["workload"]
    count, good = B.BenchReport.comparable(left, right)
    rows = [(s, x, y) for s, x, y in zip(WINDOW, left, right) if x and y]
    relative = B.BenchReport.relative
    matched = [s for s, x, y in rows if all(relative(m, n) <= v
               for m, n, v in zip(x, y, (.08, .10, .15)))]
    require(count == len(matched), "comparability logic differs from B")
    diffs = [relative(fmean(x[i] for _, x, _ in rows), fmean(y[i] for _, _, y in rows))
             for i in range(3)] if rows else None
    return dict(comparable=good, matchedSeconds=matched, commonSeconds=len(rows),
                meanRelativeCallsEligibleBytes=diffs)


def direct(ga, gb, seconds, pad):
    # All observations within each shared stratum are used. Weight its arm
    # means by the smaller count so both arms have the same effective mix.
    strata = []
    for key in sorted(ga.keys() & gb.keys()):
        if key[0] not in seconds:
            continue
        a, b = ([ms for ms, safe in g[key] if not pad or safe] for g in (ga, gb))
        if a and b:
            strata.append((key[0], min(len(a), len(b)), fmean(a), fmean(b)))
    mass = sum(r[1] for r in strata)
    n = len({r[0] for r in strata})
    means = [math.fsum(r[1]*r[i] for r in strata)/mass if mass else None for i in (2, 3)]
    return dict(matchedSeconds=n, equivalentJobsPerArm=mass, stockMs=means[0], blankMs=means[1],
                savedMs=means[0]-means[1] if mass else None, enough=n >= SUPPORT)


def evaluate(timings, takes, groups, standard, B):
    def contrast(i, j, label):
        a, b = timings[i], timings[j]
        aa, bb = takes[i], takes[j]
        load = matching(a, b, B)
        sec = load["matchedSeconds"]
        change = {k: b[k]-a[k] for k in DISPLAY}
        world = aa["world"]["meanMs"]-bb["world"]["meanMs"]
        health = {k: bb["exactShares"][k]-v for k, v in aa["exactShares"].items()}
        return dict(order=label, fromTake=i+1, toTake=j+1, load=load, delta=change,
                    exactShareDelta=health, worldSavedMs=world,
                    direct=direct(groups[i], groups[j], sec, False),
                    directWithGap=direct(groups[i], groups[j], sec, True))

    ab, ba = contrast(0, 1, "AB"), contrast(3, 2, "BA")
    aa, bb = contrast(0, 3, "AA"), contrast(1, 2, "BB")
    orders = (ab, ba)
    controls = fmean(timings[i]["scenesHz"] for i in (0, 3))
    gain = fmean(timings[i]["scenesHz"] for i in (1, 2))-controls
    floor = dict(threePct=.03*controls, countMargin=.08,
                 spreadA=abs(aa["delta"]["scenesHz"]), spreadB=abs(bb["delta"]["scenesHz"]))
    minimum = max(floor.values())
    positive = all(p["delta"]["scenesHz"] > 0 for p in orders)
    # Use exact equality at the threshold of B's four-decimal estimates.
    throughput = positive and round(gain-minimum, 10) > 0
    require(round(minimum, 3) == standard["sceneFloorHz"] and
            round(gain, 3) == standard["gainHz"], "throughput differs from B")
    no_increase = all(v <= 0 for p in orders for v in p["exactShareDelta"].values())
    span = all(p["worldSavedMs"] >= 1-1e-8 for p in orders)

    def saved(key):
        if all(p[key]["enough"] for p in orders):
            return fmean(p[key]["savedMs"] for p in orders)
        return None

    saving, guarded = saved("direct"), saved("directWithGap")
    sufficient = saving is not None
    cost = saving >= .35-1e-8 if sufficient else None
    issues = []
    legacy = not all(t["tagged"] for t in takes)
    if legacy:
        issues.append("no per-job HUD or stage-sample provenance")
    if any(t["usedSeconds"] < SUPPORT for t in takes if t["arm"] == "B"):
        issues.append("low blank dispatch opportunity")
    if not sufficient:
        issues.append("insufficient matched clean ordinary game jobs")
    if any(t["tagged"] and (not t["stageSplit"]["sampled"]["n"] or
                            not t["stageSplit"]["unsampled"]["n"]) for t in takes):
        issues.append("sampling split unavailable")
    if guarded is not None and sufficient and (guarded >= .35-1e-8) != cost:
        issues.append("direct threshold changes under the clock sensitivity check")
    status = standard["decision"]
    if status == "HOLD":
        decision, reason = "HOLD", "standard veto"
    elif status == "INCONCLUSIVE" or not all(p["load"]["comparable"] for p in orders):
        decision, reason = "INCONCLUSIVE", "standard uncertainty or mismatched workload"
    elif "low blank dispatch opportunity" in issues:
        decision, reason = "INCONCLUSIVE", "insufficient treatment exposure"
    elif not no_increase:
        decision, reason = "HOLD", "GPU-late or missed share increased in at least one order"
    elif not throughput:
        decision, reason = "NO CLEAR GAIN", "scene rate did not clear both signs and repeat floor"
    elif issues:
        decision, reason = "INCONCLUSIVE", "direct cost or stage split unresolved"
    elif not cost:
        decision, reason = "NO CLEAR GAIN", "direct mean below 0.35 ms"
    elif not span:
        decision, reason = "NO CLEAR GAIN", "pair span did not save 1 ms in both orders"
    elif status != "REVIEW":
        decision, reason = "INCONCLUSIVE", "standard review not earned"
    else:
        decision, reason = "REVIEW ONLY", "conditional timing screen cleared"
    return dict(timingDecision=decision, reason=reason, issues=issues, standard=standard,
        contrasts=[ab, ba], repeats=[aa, bb], gates=dict(
            exactOutput="EXTERNAL RECEIPT REQUIRED", directSavedMs=saving,
            directGapSensitivityMs=guarded, directAtLeast035=cost,
            worldAtLeastOneBoth=span, signsPositive=positive, gainHz=gain,
            floorPartsHz=floor, strictFloorHz=minimum, sceneThroughput=throughput,
            noGpuLateOrMissIncrease=no_increase),
        limits=[
            "Cost screen only. Never certifies pixels, proof coverage, headset behavior or release.",
            "AA and BB are same-launch repeats. No independent same-code ABBA is present.",
            "Spot, zoom, avatar direction and transient preference changes need separate evidence.",
            "Clean excludes known VR intervals only. Selection can change when work shortens.",
            "Nonmodal layout is a proxy. Neither blank lane counts nor isolated HUD GPU time are known.",
            "Additional support rule requires 20 active B seconds and 20 matched direct seconds per order."
        ])


def screen(folder, B, adverse):
    folder = Path(folder).absolute()
    files = snapshot(folder)
    plan = B.BenchPlan.design(1043, "blank", views=["frame:90:100"], repeat=True,
                              strict=True, glance=True)
    ids = identity(folder, files, plan)
    summary = B.BenchReport.summarize(folder)
    comparison = B.BenchReport.decide([summary])
    for i, record in enumerate(summary["takes"], 1):
        t = record["timing"]
        if t["pauses"] or t["blankSeconds"] or t["overBudget"]:
            adverse.append(dict(take=i, arm=record["arm"], freezes=t["pauses"],
                                blankSeconds=t["blankSeconds"], overBudget=t["overBudget"]))
    require(len(comparison) == 1 and comparison[0]["reversed"], "different groups or missing reversal")
    score = document(folder/"score.json")
    require(covers(score, dict(runs=[summary], comparison=comparison)),
            "saved score differs from recomputed B receipts")
    records = summary["takes"]
    require(len({r["timing"]["jobsSha256"] for r in records}) == 4, "duplicate job ledgers")
    details = [take_detail(folder, r, B) for r in records]
    takes, groups = zip(*details)
    require(len({t["tagged"] for t in takes}) == 1, "changed telemetry between arms")
    require(snapshot(folder) == files, "closed evidence changed during analysis")
    verdict = evaluate([r["timing"] for r in records], takes, groups, comparison[0], B)
    return dict(readerRevision=BASELINE, windowSeconds=[4, 29], map=1043, identity=ids, adverse=adverse,
                takes=takes, **verdict)


def run(folder, B=None):
    adverse = []
    try:
        result = screen(folder, B or readers(), adverse)
        json.dumps(result, allow_nan=False)
        return result
    except Refusal as error:
        reason = str(error)
    except (KeyError, IndexError, TypeError, AttributeError, ArithmeticError, RecursionError):
        reason = "missing, malformed or inconsistent receipt or telemetry"
    except (OSError, ImportError, subprocess.SubprocessError):
        reason = "required local input or pinned reader unavailable"
    except ValueError as error:
        # Never forward a raw parse error, value or pathname.
        text = str(error).lower()
        reason = next((label for pattern, label in (
            ("map|world changed|stale link", "wrong map, stale own link or world changed"),
            ("source|resolution|eye size", "invalid source, resolution or eye"),
            ("hud dispatch|fallback", "unconfirmed HUD activation or fallback"),
            ("clock|calibrat|stamp|ledger", "invalid clock or incomplete job coverage"),
            ("focus|scheduling|foreground", "invalid scheduling evidence"),
            ("velocity|head samples|motion", "incomplete or incorrect motion"),
            ("duplicate", "duplicate input"),
            ("capture|true vr|render", "failed capture or incomplete True VR"),
            ("log|rotation", "invalid launch log boundary")
        ) if re.search(pattern, text)), "B validation or parse failure")
    return dict(timingDecision="REFUSED", reason=reason, unverifiedAdverse=adverse)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Expected one closed blank ABBA directory")
    report = run(sys.argv[1])
    print(json.dumps(report, indent=2, allow_nan=False))
    raise SystemExit(2 if report["timingDecision"] == "REFUSED" else 0)
