"""Read only the sealed GW2VR trial index, including negative and superseded evidence.

From the checkout, python -B reference/tools/trials.py --verify
No launches, live probes, file creation, remote calls, or private files.
"""
from __future__ import annotations
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

HOME = Path(__file__).resolve().parents[1]
SIZES = {"frame": (3036, 3036), "compact": (1832, 1920), "tall": (2160, 2400)}
BEFORE = "D095"
PIN = "4fb79d95896ec2f1a45fd5ef2efe0fb0cda666bcc869417197d5c370f1706e07"
STATES = ("PRIOR", "UNCERTAIN", "CHANGED", "RELATED", "UNTIMED")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def ordered(item):
    return json.dumps(item, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def folded(x):
    return sha(ordered(x).encode())


def normalized(s):
    # Keep +4 distinct from 4 and avoid substring matches such as one in bone.
    return " ".join(re.sub(r"[-_\s]+", " ", s.casefold()).split())


def read_text(path):
    return path.read_bytes().replace(b"\r\n", b"\n").decode("utf-8")


def series(path, expected):
    raw = read_text(path)
    require(sha(raw.encode()) == expected, "trial series differs from its pin")
    items = [json.loads(row) for row in raw.splitlines()]
    result = {r["id"]: r for r in items}
    require(len(result) == len(items), "duplicate trial or intervention identity")
    return result


def receipt(later, pins):
    # Reduce existing D088-D095 to the same condition vocabulary in memory.
    # Keep probe metrics in their own vocabulary and do not copy private digests.
    key = later["id"]
    revision = later["revision"]
    probe = later["playerProbe"]
    release = next((v for p, v in (("P", "0.9.51.26"), ("A", "0.9.51.25"))
                    if pins[p]["revision"] == revision), None) if probe else None
    record = dict(id=key, title=later["title"], tier="player-probe" if probe else "scored",
                  basis="probe" if probe else "stored", map=later["map"], mode=later["mode"].lower(),
                  state=later.get("decision", {}).get("decision", "probe"), variant=later["variant"],
                  revision=revision, version=release, simulatorKey=later["simulator"][:16],
                  worktreeKey=later["inputs"][:16], configKey=later["build"][:16],
                  environmentKey=later["configGroup"][:16], issues=[], observations=[],
                  sources=["E:"+key], decision=later.get("decision"))
    for take in later["observations"]:
        item = dict(take=take["take"], arm=take["arm"], pair=take["pair"], eye=take["eye"],
                    rig="frame", hz=later["requestedHz"], scale=take["scale"], source=later["source"],
                    motion=later["motion"], clock="strict" if later["strict"] else "ordinary",
                    paceKey=take["pace"][:16], role="probe" if probe else take["arm"])
        if "jobs" in take:
            item["jobsKey"] = take["jobs"][:16]
        item["probe" if probe else "scored"] = take["metrics"]
        record["observations"].append(item)
    return record


def load(root=HOME):
    """Read a reference/ directory. The immutable series end at D095."""
    root = Path(root)
    manifest = json.loads(read_text(root/"archive/trial-pins.json"))
    require(manifest.pop("contentId") == PIN == folded(manifest) and
            manifest["through"] == BEFORE and manifest["schema"] == "trials-1", "trial pin mismatch")
    pins = json.loads(read_text(root/"data/edition.json"))["sources"]
    require(pins["B"]["revision"] == manifest["B"], "historical B revision mismatch")
    early = series(root/"events/early-trials.jsonl", manifest["earlyRoot"])
    later = series(root/"events/baseline-timing.jsonl", manifest["baselineRoot"])
    families = series(root/"archive/interventions.jsonl", manifest["familyRoot"])
    require(not early.keys() & later.keys(), "repeated chronological ID")
    events = dict(early, **{k: receipt(r, pins) for k, r in later.items()})
    questions = {}
    for file in sorted((root/"data").glob("questions*.psv")):
        for row in csv.DictReader(read_text(file).splitlines(), delimiter="|", quoting=csv.QUOTE_NONE):
            require(row["id"] not in questions, "duplicate question")
            questions[row["id"]] = row["question"]
    aliases, owners = defaultdict(set), defaultdict(set)
    for code, family in families.items():
        require(set(family["questions"]) <= questions.keys() and set(family["launches"]) <= events.keys(),
                "broken question or event link in "+code)
        for term in family["aliases"]:
            aliases[normalized(term)].add(code)
        for k in family["launches"]:
            owners[k].add(code)
    require(owners.keys() == events.keys(), "event with no intervention link")
    return dict(root=root, manifest=manifest, pins=pins, families=families, aliases=aliases,
                owners=owners, events=events, questions=questions,
                tags={tag for r in early.values() for tag in r["markers"]})


def verify_sources(db):
    """Optional. Read immutable Git objects for public B ranges, never the private lab."""
    m = db["manifest"]
    paths = sorted(m["articleLines"])
    cmd = ["git", "--no-optional-locks", "--no-replace-objects", "-C", str(db["root"].parent),
           "cat-file", "--batch"]
    raw = subprocess.check_output(cmd, input="".join(m["B"]+":"+p+"\n" for p in paths).encode(),
                                  stderr=subprocess.DEVNULL)
    items = []
    pos = 0
    for path in paths:
        stop = raw.index(b"\n", pos)
        header = raw[pos:stop].split()
        require(len(header) == 3 and header[1] == b"blob", "missing B source")
        end = stop + 1 + int(header[2])
        body = raw[stop+1:end]
        items.append((path, len(body.splitlines()), len(body), sha(body)))
        pos = end + 1
    require(pos == len(raw) and folded(items) == m["articleSet"], "public source set mismatch")
    return len(paths)


def verify(db):
    """Check joins, role assignment, comparison units, take identity, source bounds and examples."""
    m, events, families = db["manifest"], db["events"], db["families"]
    require(set(events) == {"D%03d"%i for i in range(1, 96)} | {"D013-NW"}, "event gap")
    ids = []
    for k, r in events.items():
        observations = r["observations"]
        ordinal = {t["take"] for t in observations}
        require(len(ordinal) == len(observations), "duplicate ordinal in "+k)
        if "roles" in r:
            assigned = [i for group in r["roles"].values() for i in group]
            require(len(assigned) == len(ordinal) and set(assigned) == ordinal, "role mismatch "+k)
            require(set(r["families"]) == db["owners"][k] and set(r["questions"]) ==
                    {q for f in r["families"] for q in families[f]["questions"]}, "cross-link mismatch "+k)
            require(not set(r.get("markerWithoutTrace", [])) & ordinal, "missing ordinal has data")
        for t in observations:
            if "roles" in r:
                require(t["take"] in r["roles"][t["role"]], "wrong role in "+k)
            ids.append((k, t["take"], t["paceKey"], t.get("jobsKey")))
        for ref in ("followUp", "supersededBy", "reversedBy"):
            require(ref not in r or r[ref] in events and r[ref] > k, "bad successor "+k)
        for part in r.get("reportedMatches", []):
            require(part["unit"] in ("seconds", "blocks") and part["count"] >= 0 and
                    (part["total"] is None or part["count"] <= part["total"]), "invalid reported match")
        for item in r.get("storedScreen", []):
            require(len(item["group"]) == 7, "unexpected historical score group")
            take = [t for t in observations if (t["rig"], t["eye"], t["hz"], t["scale"], t["source"],
                    t["clock"] == "strict", t["renderer"]) == tuple(item["group"])]
            require(len(take) == 2 and {t["arm"] for t in take} == {"A", "B"} and
                    take[0]["pair"] == take[1]["pair"], "score grouping "+k)
            a, b = sorted(take, key=lambda t: t["arm"])
            delta = b["scored"]["scenesHz"]-a["scored"]["scenesHz"]
            require(abs(delta-item["gainHz"]) <= .000501 and all(0 <= n <= 25 for n in item["matchedSeconds"]),
                    "score arithmetic "+k)
    for entry in [*events.values(), *families.values()]:
        for ref in entry["sources"]:
            if ref.startswith(("E:", "RET:", "SIB:")):
                require(ref.split(":")[1] in events, "missing receipt link")
                continue
            key, interval = ref.rsplit(":", 1)
            maximum = m["RPTlines"] if key == "RPT" else m["articleLines"][key.removeprefix("B:")]
            a, b = map(int, interval.split("-"))
            require(1 <= a <= b <= maximum, "source range "+ref)
    require(folded(sorted(ids)) == m["traceKeySet"], "anonymous trace join mismatch")
    counts = dict(events=len(events), early=sum("roles" in t for t in events.values()),
                  baseline=sum("roles" not in t for t in events.values()),
                  numbered=sum(k[-1].isdigit() for k in events),
                  untimed=sum(not t["observations"] for t in events.values()),
                  takes=len(ids), paceKeys=len({s[2] for s in ids}), jobsKeys=len({s[3] for s in ids if s[3]}),
                  families=len(families), terms=sum(len(f["aliases"]) for f in families.values()),
                  reportComparisons=sum(len(t.get("reportedMatches", [])) for t in events.values()),
                  storedEarly=sum(len(t.get("storedScreen", [])) for t in events.values()),
                  storedBaseline=sum(bool(t.get("decision")) for t in events.values()))
    require(counts == m["counts"] and counts["takes"] == counts["paceKeys"] and
            sum(bool(x[3]) for x in ids) == counts["jobsKeys"], "trace or launch counts differ")
    return dict(contentId=PIN, through=BEFORE, counts=counts, checkedExamples=examples(db),
                privateInputs="committed only, no files accessed")

# A variant name can cover several mechanisms. Match its own arm before
# considering a same-family exposure. A planned tag never proves activation.
RULES = {
    "blank": (("hudblank",), ("hudscan", "hudahead", "ondemand")),
    "desktop30": (("pace30",), ("pacepick",)),
    "desktop60": (("pace60hz",), ("singlelead",)),
    "flush": (("paceflush",), ()),
    "one": (("singlelead",), ("slotbudget", "pace60hz")),
    "slots": (("slotbudget",), ("singlelead",)),
    "both": (("slotbudget", "singlelead"), ()),
    "demand": (("ondemand",), ("hudblank", "slotbudget")),
    "work": (("work",), ()), "same": (("same",), ()),
    "world0": (("world0",), ()), "world4": (("world4",), ()),
}
NAMES = {
    "hudblank": "blank", "blank only": "blank", "blank cells": "blank", "blank hud": "blank",
    "singlelead": "one", "single lead": "one", "slotbudget": "slots", "one plus slots": "both",
    "singlelead plus slots": "both", "slots plus one": "both", "ondemand": "demand",
    "pair priority 0": "world0", "world priority 0": "world0", "pair priority +4": "world4",
    "world priority +4": "world4", "a/a": "same", "identical code": "same",
    "measured service": "work", "service charge": "work",
}
JOINT = {"demandblank": {"FH-23", "FH-54"}, "demand blank": {"FH-23", "FH-54"},
         "demandslots": {"FH-40", "FH-54"}, "demand slots": {"FH-40", "FH-54"}}


def select(db, term):
    key, s = term.strip().upper(), normalized(term)
    ff, aa = db["families"], db["aliases"]
    if key in db["events"]:
        return db["owners"][key], {key}, "event"
    if re.fullmatch(r"D\d{3,}", key) and int(key[1:]) > int(BEFORE[1:]):
        return set(), None, "later-event"
    if key in ff:
        return {key}, None, "family"
    if key in db["questions"]:
        return {k for k, f in ff.items() if key in f["questions"]}, None, "question"
    if s in JOINT:
        return JOINT[s], None, "components"
    if s in aa:
        return aa[s], None, "alias"
    if not s:
        return set(ff), None, "catalog"
    return {k for k, f in ff.items() if s == f["area"]}, None, "area"


def need(settings, key, value):
    if value is not None:
        require(settings.get(key, value) == value, "conflicting "+key+" constraints")
        settings[key] = value


def conditions(view, target, clock, motion, revision, eye, hz, scale, mode, source, version, simulator, inputs):
    spec = {}
    if view:
        rig, freq, pct = view.lower().split(":")
        require(rig in SIZES, "unknown rig")
        rate, factor = int(freq), int(pct)
        require(1 <= factor <= 100 and rate > 0, "invalid view")
        extent = "x".join(str(x*factor//100) for x in SIZES[rig])
        spec.update(rig=rig, eye=extent, hz=rate, scale=factor)
    for k, v in (("map", target), ("clock", clock), ("motion", motion), ("revision", revision),
                 ("eye", eye), ("hz", hz), ("scale", scale), ("mode", mode), ("source", source),
                 ("version", version), ("simulatorKey", simulator), ("worktreeKey", inputs)):
        if v is None:
            continue
        if k in ("revision", "simulatorKey", "worktreeKey"):
            require(re.fullmatch(r"[a-fA-F0-9]{7,40}", v) and (k == "revision" or len(v) <= 16),
                    "use 7-40 hex digits for revision or 7-16 for anonymous build tags")
            v = v.lower()
        if k in ("map", "hz", "scale"):
            v = int(v)
            require(v > 0 and (k != "scale" or v <= 100), "invalid numeric condition")
        if k in ("eye", "source"):
            require(re.fullmatch(r"[1-9]\d*x[1-9]\d*", v), "use WIDTHxHEIGHT")
        if k == "version" and v in (".25", ".26"):
            v = "0.9.51"+v
        need(spec, k, v)
    return spec


def cohorts(r):
    common = ("map", "mode", "revision", "version", "simulatorKey", "worktreeKey",
              "configKey", "environmentKey")
    split = ("rig", "eye", "hz", "scale", "source", "clock", "motion")
    parts = defaultdict(list)
    for t in r["observations"]:
        parts[tuple(t.get(k) for k in split)].append(t)
    if not parts:
        parts[(None,)*len(split)] = []
    for shape, items in parts.items():
        spec = {k: r.get(k) for k in common}
        spec.update(zip(split, shape))
        yield spec, items


def treatment(r, items, term, exact, tags):
    if not exact:
        return None
    s = normalized(term)
    name = NAMES.get(s, s)
    # Historic switches with no dedicated rule are preserved verbatim.
    if name not in RULES:
        if s not in tags:
            return None
        include, exclude = (s,), ()
    elif name == r.get("variant") and r["tier"] == "scored":
        return [o["take"] for o in items if name == "same" or o.get("arm") == "B"]
    else:
        include, exclude = RULES[name]
    tagged = r.get("markers", {})
    def present(tag, index):
        return 0 in tagged.get(tag, []) or index in tagged.get(tag, [])
    return [o["take"] for o in items if all(present(k, o["take"]) for k in include) and
            not any(present(k, o["take"]) for k in exclude)]


def screens(r, cond):
    result = [s for s in r.get("storedScreen", ()) if s["group"][:5] ==
              [cond[k] for k in ("rig", "eye", "hz", "scale", "source")]]
    if r.get("decision"):
        result.append(r["decision"])
    return result


def project(r, cond, items, spec, term, kind, details, tags):
    unknown, different = [], []
    for k, v in spec.items():
        actual = cond.get(k)
        if actual is None:
            unknown.append(k)
        elif not (actual.startswith(v) if k in ("revision", "simulatorKey", "worktreeKey") else actual == v):
            different.append(k)
    tagged = treatment(r, items, term, kind == "alias", tags)
    match = ("UNTIMED" if not items else "RELATED" if tagged == [] or kind == "components" else
             "CHANGED" if different else "UNCERTAIN" if unknown or r["state"] == "unexposed" else "PRIOR")
    comparisons = screens(r, cond)
    result = dict(id=r["id"], title=r["title"], match=match, differing=different,
                  unknown=unknown, conditions=cond, tier=r["tier"], basis=r["basis"], state=r["state"],
                  issues=r.get("issues", []), recipeTakes=tagged,
                  roles={str(t["take"]): t["role"] for t in items},
                  historicalScreen=comparisons, reportedMatches=r.get("reportedMatches", []),
                  sources=r["sources"])
    result.update({k: r[k] for k in ("finding", "limit", "reopen", "supersededBy", "followUp",
                                     "reversedBy", "reportedMap", "markerWithoutTrace") if k in r})
    if details:
        result.update(observations=items, markers=r.get("markers", {}))
    return result


def query(db, term="", *, view=None, target=None, clock=None, motion=None, revision=None,
          eye=None, hz=None, scale=None, mode=None, source=None, version=None, simulator=None,
          inputs=None, hazard=None, matched=False, details=False, group_by="intervention"):
    """Return all neighbors. Contradictions and missing fields remain visible.

    State is a prior-work classification, never permission to run a test.
    """
    s = normalized(term)
    if s in (".25", ".26", "0.9.51.25", "0.9.51.26"):
        require(not version or version[-3:] == s[-3:], "conflicting player version")
        version = s
    require(not hazard or any(hazard in f["hazards"] for f in db["families"].values()),
            "unknown hazard category")
    requested = conditions(view, target, clock, motion, revision, eye, hz, scale, mode, source,
                           version, simulator, inputs)
    families, only, kind = select(db, term)
    found = [db["families"][k] for k in sorted(families)
             if not hazard or hazard in db["families"][k]["hazards"]]
    active = {f["id"] for f in found}
    events = db["events"]
    groups = []
    for k in sorted(only if only is not None else {k for f in found for k in f["launches"]}):
        owners = sorted(active & db["owners"][k])
        if not owners:
            continue
        for shape, items in cohorts(events[k]):
            entry = project(events[k], shape, items, requested, term, kind, details, db["tags"])
            entry["families"] = owners
            groups.append(entry)
    groups.sort(key=lambda g: (STATES.index(g["match"]), -int(g["id"][1:4]), min(g["roles"], default="")))
    counts = Counter(g["match"] for g in groups)
    if kind == "later-event":
        state = "AFTER_CUTOFF"
    elif kind == "components":
        state = "COMPONENTS"
    elif not found:
        state = "UNINDEXED"
    elif not groups:
        state = "REPORT_ONLY"
    else:
        state = next(k for k in STATES if counts[k])
    if matched:
        groups = [g for g in groups if g["historicalScreen"] or g["reportedMatches"]]
    mapping = defaultdict(list)
    by_id = {f["id"]: f for f in found}
    for n, g in enumerate(groups):
        c = g["conditions"]
        if group_by == "intervention":
            keys = g["families"]
        elif group_by in ("hazard", "question"):
            field = "hazards" if group_by == "hazard" else "questions"
            keys = sorted({v for i in g["families"] for v in by_id[i][field]})
        elif group_by == "version":
            keys = [" / ".join(str(c[k] or "?") for k in ("version", "revision", "simulatorKey", "worktreeKey"))]
        elif group_by == "conditions":
            keys = [" / ".join(str(c[k] or "?") for k in ("map", "mode", "rig", "eye", "hz", "scale", "source", "clock", "motion"))]
        else:
            require(group_by == "state", "unknown grouping")
            keys = [g["state"]]
        for key in keys or ["unknown"]:
            mapping[key].append(n)
    advice = {
        "PRIOR": "Read the prior decision. Stop an unchanged repeat unless a named defect changes its scope.",
        "CHANGED": "Conditions differ. State what that difference can discriminate before spending another take.",
        "UNCERTAIN": "Resolve the missing identity or exposure first. A missing field cannot establish novelty.",
        "UNTIMED": "This attempt has no usable pace data. Preserve the failure and repair the evidence gap.",
        "RELATED": "The family is related. Establish the exact intervention before interpreting its outcomes.",
        "COMPONENTS": "Only the constituents are indexed. Test an interaction hypothesis separately.",
        "REPORT_ONLY": "Read the scoped report. No numbered launch was established for this family.",
        "UNINDEXED": "Check alternate names and later evidence before claiming a gap.",
        "AFTER_CUTOFF": "Check subsequent events in the reference. This immutable series ends earlier.",
    }
    return dict(through=BEFORE, contentId=PIN, status=state, advice=advice[state], resolution=kind,
                constraints=requested, conditionCounts=dict(counts), matchedOnly=matched,
                families=found, groups=groups, groupedBy=group_by, index=dict(mapping),
                note="Through D095. Inspect later events and the question register. No result authorizes a launch.")


def examples(db):
    case = dict(view="frame:90:100", target=1043, motion="glance")
    repeat = query(db, "single lead", clock="ordinary", **case)
    hits = [g for g in repeat["groups"] if g["match"] == "PRIOR"]
    require([g["id"] for g in hits] == ["D087", "D086"] and hits[0]["recipeTakes"] == [4]
            and hits[0]["historicalScreen"][0]["decision"] == "HOLD", "reverse trial example")
    blank = query(db, "blank", clock="strict", **case)
    require(blank["status"] == "CHANGED" and {g["id"] for g in blank["groups"]} == {"D025", "D026"} and
            all("map" in g["unknown"] for g in blank["groups"]), "changed conditions example")
    require(query(db, "blank", target=375)["status"] == "UNCERTAIN", "missing map example")
    require(query(db, "demandBlank")["status"] == "COMPONENTS", "joint intervention example")
    require(query(db, "spare pictures")["status"] == "REPORT_ONLY", "unlinked report example")
    require(query(db, "D013-NW")["status"] == "UNTIMED", "missing trace example")
    require(query(db, "D001")["groups"][0]["supersededBy"] == "D002", "correction example")
    changed = query(db, "demand", **case)["groups"]
    require(len({g["conditions"]["revision"] for g in changed}) == 1 and
            len({g["conditions"]["worktreeKey"] for g in changed}) == 2, "worktree example")
    require(query(db, "work", target=375)["status"] == "CHANGED", "different map example")
    require(query(db, "undocumented-test-proposal")["status"] == "UNINDEXED", "unknown term example")
    older = query(db, ".25")["groups"]
    require({g["id"] for g in older if g["match"] == "PRIOR"} == {"D088", "D091"}, "version filter")
    paced = query(db, "pace53")["groups"]
    require([g["id"] for g in paced if g["match"] == "PRIOR"] == ["D030"], "pacing switch filter")
    require(query(db, "D096")["status"] == "AFTER_CUTOFF", "later trial boundary")
    require(query(db, "slotbudget")["groups"][0]["recipeTakes"] == [2, 5], "combined intervention filter")
    return 14

def show(result, limit):
    print(result["status"], "through", result["through"], "·", result["resolution"],
          "·", len(result["groups"]), "condition groups")
    print(result["advice"])
    for f in result["families"][:limit]:
        print(f["id"], f["state"], f["scope"], "·", " ".join(f["questions"]))
        print("  Prior", f["disqualifier"])
        print("  Reopen", f["reopen"])
    if len(result["families"]) > limit:
        print("More scopes available with --json or a larger --limit.")
    for g in result["groups"][:limit]:
        c = g["conditions"]
        settings = " ".join(k+"="+str(c[k] or "?") for k in
                            ("eye", "hz", "scale", "map", "source", "clock", "motion"))
        print(g["id"], g["match"], g["state"], "·", settings, "·", g["title"])
        if g["differing"] or g["unknown"]:
            print("  Different", ",".join(g["differing"]) or "-", "unknown", ",".join(g["unknown"]) or "-")
        if g["recipeTakes"] is not None:
            print("  Recipe ordinals", g["recipeTakes"])
        print("  Evidence", g["tier"], g["basis"], "·", g.get("finding", "see the event"))
        if g.get("reportedMatches"):
            print("  Reported", ", ".join(
                "{} {}/{} {}".format(s["scope"], s["count"], s["total"] or "?", s["unit"])
                for s in g["reportedMatches"]))
        for score in g["historicalScreen"]:
            print(" ", score["decision"], score["gainHz"], "selected/s, comparable",
                  score["matchedSeconds"], "of 25 each ·", ", ".join(score["flags"]) or "no stored flags")
        if g.get("limit") or g.get("issues"):
            print("  Limits", g.get("limit", ""), ", ".join(g["issues"]))
        for field in ("supersededBy", "reversedBy", "followUp"):
            if field in g:
                print(" ", field, g[field])
    if len(result["groups"]) > limit:
        print("More groups available with --json or a larger --limit.")
    if result["groupedBy"] != "intervention":
        for label, positions in list(result["index"].items())[:limit]:
            print(label, "·", " ".join(sorted({result["groups"][i]["id"] for i in positions})))
    print(result["note"])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("term", nargs="*", help="Exact alias, family, area, Q ID or event ID")
    ap.add_argument("--view", help="rig:Hz:scale, e.g. frame:90:100")
    ap.add_argument("--map", dest="target", type=int)
    ap.add_argument("--clock", choices=("ordinary", "strict"))
    ap.add_argument("--motion", choices=("pan", "glance"))
    ap.add_argument("--mode", choices=("fixed", "orbit"))
    ap.add_argument("--eye", help="Measured eye extent, e.g. 1821x1821")
    ap.add_argument("--source", help="Measured source at start")
    for name in ("hz", "scale"):
        ap.add_argument("--"+name, type=int)
    for name in ("revision", "simulator", "inputs", "version", "hazard"):
        ap.add_argument("--"+name)
    ap.add_argument("--group-by", choices=("intervention", "conditions", "version", "hazard",
                                          "question", "state"), default="intervention")
    ap.add_argument("--matched", action="store_true", help="Display groups with a stored screen or reported match count")
    ap.add_argument("--details", action="store_true", help="Include individual take metrics in JSON")
    ap.add_argument("--json", action="store_true", help="All matching scopes and groups, ignores text limit")
    ap.add_argument("--limit", type=int, default=8, help="Text groups and family descriptions to show")
    ap.add_argument("--verify", action="store_true", help="Verify the anonymous joins and examples")
    ap.add_argument("--verify-source", action="store_true", help="Also compare public blobs in local Git")
    args = vars(ap.parse_args())
    db = load()
    check, source = args.pop("verify"), args.pop("verify_source")
    if check or source:
        result = verify(db)
        if source:
            result["gitBlobs"] = verify_sources(db)
        print(ordered(result))
        return
    show_json, limit = args.pop("json"), args.pop("limit")
    require(limit > 0, "use a positive text limit")
    args["term"] = " ".join(args["term"])
    result = query(db, **args)
    if show_json:
        print(ordered(result))
    else:
        show(result, limit)


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    try:
        main()
    except (ValueError, KeyError, IndexError, OSError, subprocess.SubprocessError) as e:
        sys.exit("Trial check failed. "+str(e))
