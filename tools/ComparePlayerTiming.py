"""Compare two WorldTransitionTests executables with a simulated headset.

The only executable mode used here is D3D11 WARP. A directory holds the
raw output of each test run. Existing results can be analysed without
executing anything. No account, game or headset access is needed.
"""
import argparse
import csv
import io
import math
import re
import subprocess
import sys
from pathlib import Path

# (world fence delay, pose query delay) in ms. Alternate the first
# executable for adjacent profiles and reverse it in every new round.
PROFILES = ((190, 120), (400, 60), (130, 80), (70, 48),
            (450, 120), (68, 31), (20, 31), (0, 0))
# The two more detailed fixtures retain the same checks with larger
# fully linked characters. Compare like for like, including every part.
OUTFITS = {"simple": (2, 1), "layered": (11, 4), "heavy": (18, 5)}
OUTFIT_PROFILES = ((68, 31), (400, 60), (190, 120), (0, 0))
FIXTURE = re.compile(r"^Character fixture\. Parts (\d+), streamed (\d+), vertex bytes (\d+)\.$", re.M)
ACTOR = re.compile(
    r"^Actor pipeline posts (\d+) ready \d+ recognized \d+ both \d+ updated \d+\. "
    r"Pairs (\d+) joined (\d+), parts (\d+) streamed (\d+) animated (\d+), "
    r"changes (\d+), mixed (\d+) unequal (\d+), backward (\d+), "
    r"full scenes (\d+), duration ([\d.]+) ms\.$", re.M)
HOLDS = re.compile(
    r"^Continuous (\d+) changes (\d+) longest ([\d.]+) ms\. "
    r"Holds reaching 100/200 ms (\d+)/(\d+)\. Early copies (\d+)\.$", re.M)
TRANSFERS = re.compile(
    r"^Player transfers\. Boundary (\d+), early (\d+), live beyond ordinary table (\d+)\.$", re.M)
REPAIR = re.compile(r"^Repair tags / updates L (\d+)/(\d+) R (\d+)/(\d+)\.$", re.M)
KEYS = ("posts", "pairs", "joined", "parts", "streamed", "animated", "changes",
        "mixed", "unequal", "backward", "scenes")
SUCCESS = "PASS: dynamic attachment and torso through capture, worker and stereo presentation."


def profiles(outfit):
    return PROFILES if outfit == "simple" else OUTFIT_PROFILES


def plan(rounds, outfit="simple"):
    for run in range(rounds):
        for i, (scene, pose) in enumerate(profiles(outfit)):
            order = ("new", "old") if (i + run) % 2 else ("old", "new")
            for label in order:
                yield run, scene, pose, label


def arguments(scene, pose, outfit="simple"):
    if outfit != "simple":
        if outfit not in OUTFITS:
            raise ValueError("Unknown outfit")
        return ["--warp", f"--strafe-{outfit}", str(scene), str(pose)]
    if not (scene or pose):
        return ["--warp", "--strafe"]
    return ["--warp", "--strafe-delayed", str(scene), str(pose)]


def parse(text, run, scene, pose, label, outfit="simple"):
    text = text.replace("\r", "").strip()
    parts, streams = OUTFITS[outfit]
    fixture = FIXTURE.findall(text)
    # The original two-part executable predates the fixture heading.
    if fixture or outfit != "simple":
        if len(fixture) != 1 or tuple(map(int, fixture[0])) != (parts, streams, 56 * sum(
                666 + i * 555 for i in range(streams))):
            raise ValueError("Unexpected character geometry")
    actors, holds = ACTOR.findall(text), HOLDS.findall(text)
    transfers, repair = TRANSFERS.findall(text), REPAIR.findall(text)
    # A measured baseline may stall completely or only show animation
    # on unshifted camera frames. Keep each failure visible. A candidate
    # must always pass, as must all render and stereo consistency checks.
    failure = (label == "old" and text.endswith("\nstatus=1") and
               text.count("FAIL:") == 1 and SUCCESS not in text)
    stalled = failure and "FAIL: Missing strafe or displaced camera samples" in text.splitlines()
    missed = failure and "FAIL: Verified pose dropped on a camera change" in text.splitlines()
    if not (stalled or missed) and (not text.endswith("\nstatus=0") or SUCCESS not in text or "FAIL:" in text):
        raise ValueError("Test failed or did not finish")
    if len(actors) != 2 or len(holds) != 2 or len(repair) != 2:
        raise ValueError("Expected a warmup and a complete measurement")
    if len(transfers) not in (0, 2) or (label == "new" and not transfers):
        raise ValueError("Missing player transfer counters")
    row = dict(version=label, run=run + 1, scene_ms=scene, pose_ms=pose, stalled=int(stalled),
               missed_shift=int(missed), startup_ms=float(holds[0][2]), elapsed_ms=float(actors[1][-1]))
    row.update(zip(KEYS, map(int, actors[1][:-1])))
    row.update(longest_ms=float(holds[1][2]), h100=int(holds[1][3]), h200=int(holds[1][4]))
    row.update(zip(("boundary", "early", "live"), map(int, transfers[-1]) if transfers else ("", "", "")))
    if stalled:
        motion = re.findall(r"^Strafe\. Shifted (\d+) of \d+ posts\. Motion (\d+),", text, re.M)
        if len(motion) != 2 or int(motion[1][0]) == 0 or int(motion[1][1]) or row["animated"]:
            raise ValueError("The baseline failure is not an isolated animation stall")
    elif not row["animated"]:
        raise ValueError("Missing animation")
    if missed:
        reports = [line for line in text.splitlines() if line.startswith("Strafe.")]
        motion = re.fullmatch(r"Strafe\. Shifted (\d+) of (\d+) posts\. Motion (\d+), "
                              r"previous 0, opaque 0, withheld 0\.", reports[-1] if len(reports) == 2 else "")
        if not motion:
            raise ValueError("The failed baseline needs a measured camera miss without rejected poses")
        shifted, posts, moving = map(int, motion.groups())
        if not 0 < shifted < posts <= row["posts"] or not 0 < moving <= row["pairs"]:
            raise ValueError("Missing shifted and unshifted baseline measurements")
    if not all(math.isfinite(row[k]) and row[k] >= 0 for k in ("startup_ms", "elapsed_ms", "longest_ms")):
        raise ValueError("Invalid duration")
    if row["elapsed_ms"] < 4900 or not 0 < row["changes"] <= row["pairs"]:
        raise ValueError("Partial or empty measurement")
    if (not row["scenes"] or row["pairs"] != row["joined"] or row["parts"] != parts * row["joined"]
            or row["streamed"] != streams * row["joined"] or any(row[k] for k in ("mixed", "unequal", "backward"))
            or row["animated"] > row["parts"] or row["animated"] % parts
            or any(int(n) != row["animated"] for n in repair[1])):
        raise ValueError("Missing, mixed, reversed or inconsistent stereo parts")
    return row


def compare(folder, rounds, executables=None, outfit="simple"):
    if executables:
        folder.mkdir(parents=True, exist_ok=False)
    for run, scene, pose, label in plan(rounds, outfit):
        path = folder / f"{label}-{scene}-{pose}-{run}.log"
        if executables:
            print(path.name, file=sys.stderr, flush=True)
            cmd = [str(executables[label]), *arguments(scene, pose, outfit)]
            with path.open("xb") as stream:
                # A failed baseline can flush stderr in the middle of a
                # buffered stdout line. Keep the measurements intact.
                result = subprocess.run(cmd, stdout=stream, stderr=subprocess.PIPE, timeout=45)
                if result.stderr:
                    stream.write(b"\n" + result.stderr)
                stream.write(f"\nstatus={result.returncode}\n".encode("ascii"))
        try:
            yield parse(path.read_text(encoding="utf-8"), run, scene, pose, label, outfit)
        except ValueError as error:
            raise ValueError(f"{path.name} — {error}") from error


def totals(rows):
    """Use summed durations, keeping startup and both stall thresholds separate."""
    sec = sum(r["elapsed_ms"] for r in rows) / 1000
    result = {k: sum(r[k] for r in rows) for k in ("h100", "h200", "pairs", "changes", "scenes")}
    for k in ("pairs", "changes", "scenes"):
        result[k + "_per_s"] = result[k] / sec
    for k in ("longest_ms", "startup_ms"):
        result[k] = max(r[k] for r in rows)
    return result


def to_csv(rows):
    buffer = io.StringIO()
    writer = csv.DictWriter(buffer, fieldnames=list(rows[0]), lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return buffer.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="New results folder, or an existing folder for analysis")
    parser.add_argument("--run", type=Path, nargs=2, metavar=("OLD", "NEW"),
                        help="Run two local WorldTransitionTests executables. The default only reads logs.")
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--outfit", choices=tuple(OUTFITS), default="simple",
                        help="Select the same synthetic part count in both executable builds")
    parser.add_argument("--csv", action="store_true", help="Print all measured rows in CSV format")
    args = parser.parse_args()
    if not 1 <= args.rounds <= 20:
        parser.error("Use between 1 and 20 rounds")
    executables = None
    if args.run:
        if not all(p.is_file() for p in args.run):
            parser.error("Both executable files must exist")
        executables = dict(zip(("old", "new"), (p.resolve() for p in args.run)))
    try:
        rows = list(compare(args.directory, args.rounds, executables, args.outfit))
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.error(str(error))
    stalled = sum(r["stalled"] for r in rows)
    if stalled:
        print(f"Included {stalled} measured baseline failures with zero animation updates", file=sys.stderr)
    missed = sum(r["missed_shift"] for r in rows)
    if missed:
        print(f"Included {missed} measured baseline failures with no shifted camera match", file=sys.stderr)
    if args.csv:
        sys.stdout.write(to_csv(rows))
        return
    print("Scene Pose Build   Pose/s  Pairs/s  Scene/s   H100  H200  Worst(ms) Start(ms)")
    for scene, pose in sorted(profiles(args.outfit)):
        for label in ("old", "new"):
            stats = totals([r for r in rows if r["version"] == label and
                            (r["scene_ms"], r["pose_ms"]) == (scene, pose)])
            print(f"{scene:5d} {pose:4d} {label:>5s} {stats['changes_per_s']:8.2f} "
                  f"{stats['pairs_per_s']:8.2f} {stats['scenes_per_s']:8.2f} "
                  f"{stats['h100']:6d} {stats['h200']:5d} {stats['longest_ms']:10.2f} "
                  f"{stats['startup_ms']:9.2f}")


if __name__ == "__main__":
    main()
