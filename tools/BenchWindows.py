"""Read an intact shape study through the current player's panel locator."""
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


def summarize(report):
    lines = report.splitlines()
    footer = re.fullmatch(r"eligible=(\d+) samples=(\d+) pending=([01])", lines[-1] if lines else "")
    require(footer and int(footer[2]) == len(lines)-1 and int(footer[1]), "Incomplete geometry report")
    rows = [s.split() for s in lines[:-1]]
    require(all(len(row)>=2 and int(row[0])==i and row[1].isdecimal() for i,row in enumerate(rows,1)),
            "Missing frame in geometry report")
    require(sum(row[2:] != ["incomplete"] for row in rows)==int(footer[1]), "Coverage mismatch")
    print(lines[-1])
    for shapes, group in itertools.groupby(rows, key=lambda row: row[2:]):
        g = list(group)
        print(f"{g[0][0]}..{g[-1][0]} ({len(g)}) at {g[0][1]}..{g[-1][1]}", *shapes or ["-"])


def replay(lab, args):
    require(args.jobs in range(1,17) and not any(lab.audit.iterdir()), "Check job count and finish existing runs")
    lab.storage(512*MIB)
    try:
        cfg, env, before = lab.cache(), lab.dev_env(), fingerprint()
        call([cfg["CMAKE_COMMAND"], "--build", lab.build, "-j", str(args.jobs),
              "--target", "HudWindowTests"], env, lab.lab/"bench-shapes.log")
        exe = plain(lab.build/"HudWindowTests.exe")
        print("Geometry candidates only. Detector", before, sha(exe))
        for label in args.names:
            folder = lab.lab/checked_id(label)
            for stamp, name, raw in tables(folder):
                output = subprocess.run([str(exe),"--shapes"], env=env, input=raw,
                                        stdout=subprocess.PIPE, check=True)
                print(label, name, "receipt", stamp["receipt"], "bytes", hashlib.sha256(raw).hexdigest())
                summarize(output.stdout.decode("ascii"))
        require(before==fingerprint(), "Source changed during check")
    finally:
        lab.storage(0)
