"""Review the current source locator using bounded historical draw samples."""
from collections import Counter
from dataclasses import dataclass
import hashlib
import itertools
import re
import subprocess

from BenchEvidence import diagnostic, require
from BenchLab import call, fingerprint, plain, sha
from BenchPlan import MIB
from BenchRun import checked_id, progress


def tables(folder):
    meta, data, identity = diagnostic(folder)
    plan = meta["trial"]
    n = len(plan["takes"])
    require(plan["variant"] == "windowstudy" and progress(folder, meta, data) == ("finished", n),
            "Expected a closed shape study with all owner receipts")
    names = {f"shapes-{i:02}.tsv" for i in range(1, n+1)}
    require({p.name for p in folder.glob("shapes-*.tsv")} == names, "Shape take set differs")
    for name in sorted(names):
        path = plain(folder/name)
        require(0 < path.stat().st_size <= 12*MIB, "Invalid shape size")
        yield identity, name, path.read_bytes()


@dataclass(frozen=True)
class Sample:
    index: int
    tick: int
    state: str
    used: int
    matrices: int
    other: int
    total: int
    dimmer: int
    shapes: tuple

    @classmethod
    def parse(cls, line, before):
        fields = line.split()
        require(len(fields) >= 8 and fields[2] in ("ok", "invalid", "empty", "refused", "limit", "unresolved"),
                "Missing window state")
        require(all(re.fullmatch("[0-9]{1,10}", fields[i]) for i in (0,1,3,4,5,6,7)),
                "Invalid window counts")
        row = cls(int(fields[0]), int(fields[1]), fields[2], *map(int, fields[3:8]), tuple(fields[8:]))
        require(row.index == (before.index+1 if before else 1) and row.tick < 2**32 and
                (not before or 260 <= step(row, before) < 2**31), "Invalid window sample sequence")
        require(row.matrices <= row.used and row.used+row.other <= row.total <= 768 and row.dimmer <= 1,
                "Draw count mismatch")
        require(row.state != "empty" or not row.used, "Nonempty data marked empty")
        require(row.state != "ok" or 0 < row.used and row.matrices <= 128, "Invalid accepted frame")
        require(row.state != "limit" or row.matrices >= 128, "Limit below capacity")
        require(row.state != "unresolved" or row.dimmer and row.used, "Missing dimmer")
        if row.dimmer and row.state=="ok":
            require(len(row.shapes)==1 and row.shapes[0].startswith("D"), "Missing decision")
        require(not row.shapes or row.state in ("ok", "refused"), "Unexpected body on excluded frame")
        for s in row.shapes:
            match = re.fullmatch(r"(T|L|R|D\??)(-?\d+),(-?\d+),(-?\d+),(-?\d+)", s)
            require(match, "Malformed geometry")
            if match[1] == "D":
                require(row.dimmer and len(row.shapes)==1, "Ambiguous decision")
            if match[1] == "D?":
                require(not row.dimmer, "Doubtful frame already has a dimmer")
        return row


def step(a,b):
    return (a.tick-b.tick) & 0xffffffff


def summarize(report, *, details=False):
    lines = report.splitlines()
    footer = re.fullmatch(r"samples=([0-9]{1,3}) pending=([01]) version=([23])", lines[-1] if lines else "")
    require(footer and int(footer[1])==len(lines)-1 and 0 < len(lines)-1 <= 136-int(footer[2]),
            "Incomplete geometry report")
    rows = []
    for line in lines[:-1]:
        rows.append(Sample.parse(line, rows[-1] if rows else None))
    counts = Counter(r.state for r in rows)
    result = [lines[-1] + " " + " ".join(f"{s}={counts[s]}" for s in
              ("ok", "refused", "limit", "invalid", "empty", "unresolved")) +
              f" other-target-draws={sum(r.other for r in rows)}" +
              f" peak-draws={max(r.used for r in rows)} peak-transforms={max(r.matrices for r in rows)}" +
              f" max-step-ms={max((step(a,b) for a,b in zip(rows[1:],rows)),default=0)}"]
    if not counts["ok"]:
        result.append("No accepted geometry in this take. Do not infer an absent menu.")
    if details:
        result.append("sample tick status used transforms other total dimmer candidates")
        result.extend(lines[:-1])
    for (state,dim,shapes), group in itertools.groupby(rows, key=lambda r: (r.state,r.dimmer,r.shapes)):
        g = list(group)
        max_step = max((step(a,b) for a,b in zip(g[1:],g)), default=0)
        result.append(f"{g[0].index}..{g[-1].index} ({len(g)}) at {g[0].tick}..{g[-1].tick} "
                      f"max-step-ms={max_step} {state} dimmer={dim} " + (" ".join(shapes) or "-"))
    return "\n".join(result)


def replay(lab, args):
    require(args.jobs in range(1,17) and not any(lab.audit.iterdir()), "Check job count and finish existing runs")
    lab.storage(512*MIB)
    try:
        cfg, env, before = lab.cache(), lab.dev_env(), fingerprint()
        call([cfg["CMAKE_COMMAND"], "--build", lab.build, "-j", str(args.jobs),
              "--target", "HudWindowTests"], env, lab.lab/"bench-shapes.log")
        exe = plain(lab.build/"HudWindowTests.exe")
        digest = sha(exe)
        results = [f"Geometry candidates only. Detector {before} {digest}"]
        for label in args.names:
            folder = lab.lab/checked_id(label)
            for stamp, name, raw in tables(folder):
                output = subprocess.run([str(exe),"--shapes"], env=env, input=raw, timeout=30,
                                        stdout=subprocess.PIPE, check=True)
                results.append(f"{label} {name} receipt {stamp['receipt']} bytes {hashlib.sha256(raw).hexdigest()}")
                results.append(summarize(output.stdout.decode("ascii"), details=args.samples))
        require(before==fingerprint() and digest==sha(exe), "Source or reader changed during check")
    finally:
        lab.storage(0)
    print("\n".join(results))
