"""Read-only provenance checks for a motion-host comparison. No image access."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from MotionTiming import read, report


def isolate(data, meta):
    size = meta["previousLogBytes"]
    if not isinstance(size, int) or size < 0 or size > len(data):
        raise ValueError("Log shrank or has no reliable boundary")
    if size and hashlib.sha256(data[:size]).hexdigest() != meta["previousLogSha256"].lower():
        raise ValueError("Log rotated or belongs to another launch")
    return data[size:]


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


def coverage(rows):
    shown = [r for r in rows if r["projected"]]
    if not shown or any(not 0 <= r["interior"] <= r["outside"] <= 2048 for r in shown):
        raise ValueError("No valid distant-ray coverage grid")
    return dict(sampledRays=len(shown)*2048,
                outsideRays=int(sum(r["outside"] for r in shown)),
                interiorRays=int(sum(r["interior"] for r in shown)),
                edgeFrames=sum(r["outside"] > 0 for r in shown))


def verify(directory):
    meta = json.loads((directory / "Run.json").read_text(encoding="utf-8-sig"))
    if (not re.fullmatch("[0-9a-fA-F]{40}", meta["revision"]) or
        any(not re.fullmatch("[0-9a-fA-F]{64}", meta[key]) for key in
            ("simSha256", "installedSha256", "buildConfigSha256"))):
        raise ValueError("Missing or malformed build identity")
    target = meta["requestedMap"]
    if not target or int((directory / "target-map.txt").read_text()) != target:
        raise ValueError("Missing or mismatched destination")
    tail = isolate((directory / "GW2VR.log").read_bytes(), meta)
    if tail != (directory / "ThisSession.log").read_bytes():
        raise ValueError("Session log differs from the recorded suffix")
    times = starts(tail, target)
    marks = meta["markers"]
    for name in marks:
        item = "at-position" if name == "wait-position" else name
        if not re.fullmatch(r"[a-z][a-z0-9-]*", item) or not (directory / item).is_file():
            raise ValueError("Missing marker")
    expected = sum(m.startswith("eighty-") for m in marks)
    paths = sorted(directory.glob("pace-*.tsv"))
    if not 1 <= expected <= 6 or expected != len(paths) or expected != len(times):
        raise ValueError("Timing file and start counts do not match the 80 Hz plan")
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
        if summary[:3] != ("worker", "1821x1821", 80) or meta["scalePercent"] != 60:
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
        results.append(dict(file=path.name, started=at, sha256=digest,
                            displayHz=float(summary[5]), long=summary[7],
                            missed=summary[4], observedSourceHz=float(summary[8]),
                            advancedSourceHz=round(sum(steps)/seconds, 2),
                            pairsHz=float(summary[9]), scenesHz=float(summary[10]),
                            wallSamples=sum(int(r["panGate"]) & 16 != 0 for r in turns),
                            clearedSamples=sum(int(r["panGate"]) & 32768 != 0 for r in turns),
                            turnSamples=len(turns), moving=summary[-6], held=summary[-5],
                            panStep=float(summary[-4]), panP95=float(summary[-3]),
                            panError=float(summary[-2]), **coverage(rows)))
    return dict(revision=meta["revision"], binary=meta["simSha256"],
                map=target, takes=results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.directory), indent=2))
