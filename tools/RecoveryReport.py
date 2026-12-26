"""Read the normal GW2VR log and its two rotations. No journal or screen capture.

    python tools/RecoveryReport.py <GW2VR add-on folder>
    python tools/RecoveryReport.py <oldest.log> <next.log> <newest.log> --all

Only known messages and numerical fields are used. Never copy arbitrary log
lines, absolute timestamps, paths, window names or raw game input to output.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
import re


LOG = re.compile(r"(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3})\s+"
                 r"\[(?:GW2 VR|Host)\]\s+\[\w+\]\s+(.+)")
START = re.compile(r"GW2VR (\d+\.\d+\.\d+\.\d+) starts on its own\.")
VIEW = re.compile(
    r"Render state (off|preparing|depth \(parked\)|depth|orbit|fixed), "
    r"selected (Depth|True VR Orbit|True VR Fixed), paused (\d+)\. "
    r"Head requested (\d+), active (\d+), failed (\d+)\. Early (\d+), lanes (\d+)\. "
    r"GPU (\d+), scenery (\d+) \((\d+) MiB\), poses (\d+), edges (\d+), "
    r"pace (\d+), light (\d+), effects (\d+), detail (\d+)\.")
PROGRAMS = re.compile(
    r"Programs \d+\. VS creation calls (\d+), distinct vertex / pixel / layout "
    r"(\d+)/(\d+)/(\d+), shared bindings (\d+), storage (\d+\.\d+) MiB, refused (\d+)\.")
CAPTURE = re.compile(r"Starting third-person capture on map (\d+)\. Shaders (\d+),")
RETRY = re.compile(r"Geometry retrying empty frame \d+\..*?, fitted (\d+), projection changes (\d+)\.")
STOP = re.compile(r"(VR capture stopped|Depth fallback)\..*?Shaders (\d+),")


@dataclass
class Retry:
    start: int
    end: int
    attempts: int = 0
    lens: int = 0

    def __str__(self):
        return (f"{self.attempts} empty retries over {(self.end-self.start)/1000:.1f} s, "
                f"{self.lens} with zero fits and changed projection")


@dataclass
class Session:
    version: str
    start: datetime
    events: list = field(default_factory=list)
    failures: list[Retry] = field(default_factory=list)
    programs: tuple | None = None
    max_calls: int | None = None
    max_refused: int = 0
    windows: int = 0
    current: Retry | None = None
    waiting: bool = False

    def calls(self, at, count):
        # Only the two versions checked against the old registration hook.
        # Crossing this limit in a fixed build is ordinary use.
        if self.version in ("0.9.51.9", "0.9.51.10") and (self.max_calls or 0) <= 4096 < count:
            self.events.append((at, "First sample past the old shader cutoff (4,096 calls)"))
        self.max_calls = max(count, self.max_calls or 0)

    def observe(self, time, message):
        at = round((time - self.start).total_seconds() * 1000)
        if match := RETRY.match(message):
            # Split on an observed acknowledgement, recalibration or
            # capture boundary. Silence alone cannot establish recovery.
            if self.current is None or at < self.current.end:
                self.current = Retry(at, at)
                self.failures.append(self.current)
                self.events.append((at, self.current))
            self.current.end = at
            self.current.attempts += 1
            self.current.lens += int(match[1]) == 0 and int(match[2]) > 0
        elif match := PROGRAMS.match(message):
            self.programs = match.groups()
            self.calls(at, int(match[1]))
            refused = int(match[7])
            if refused and not self.max_refused:
                self.events.append((at, "First reported directory refusal"))
            self.max_refused = max(refused, self.max_refused)
        elif match := VIEW.match(message):
            (view, selected, paused, desired, active, failed, early, lanes, gpu,
             scenery, memory, poses, edges, pace, light, effects, detail) = match.groups()
            self.events.append((at, f"{view} (selected {selected}, paused {paused}), "
                                f"head requested/active/failed {desired}/{active}/{failed}, "
                                f"early {early}, lanes {lanes}, GPU {gpu}, scenery {scenery} ({memory} MiB), "
                                f"poses {poses}, edges {edges}, pace {pace}, light {light}, "
                                f"effects {effects}, detail {detail}"))
        elif match := CAPTURE.match(message):
            self.current = None
            self.waiting = True
            self.calls(at, int(match[2]))
            self.events.append((at, f"Capture started on map {match[1]} at {match[2]} VS calls"))
        elif match := STOP.match(message):
            self.current = None
            self.waiting = False
            self.calls(at, int(match[2]))
            self.events.append((at, f"{match[1]} at {match[2]} VS calls"))
        elif message.startswith("Geometry waiting for stable projection "):
            self.current = None
            self.events.append((at, "Waiting for a stable projection"))
        elif re.match(r"Geometry acknowledged \d+\. published,", message):
            self.current = None
            if self.waiting:
                self.events.append((at, "First published scene observed"))
                self.waiting = False
        elif re.match(r"Stereo window \d+\. Intervals ", message):
            self.windows += 1

    def describe(self):
        calls = "unknown" if self.max_calls is None else f"{self.max_calls:,}"
        yield f"GW2VR {self.version} | {self.windows} stereo timing windows | peak reported VS calls {calls}"
        yield (f"Empty retries {sum(item.attempts for item in self.failures)} in "
               f"{len(self.failures)} groups, {sum(item.lens for item in self.failures)} with a changed projection and no fit")
        if self.programs:
            _, vs, ps, layout, shared, size, _ = self.programs
            yield (f"Last directory had {vs} vertex / {ps} pixel / {layout} layouts, "
                   f"{shared} shared bindings, {size} MiB, peak reported refusals {self.max_refused}")
        else:
            yield "Directory refusals unknown (no program sample)"
        for at, event in self.events:
            yield f"{at/1000:9.2f} s  {event}"


def read(lines):
    session = None
    for line in lines:
        if not (match := LOG.match(line)):
            continue
        msg = match[2]
        if not msg.startswith(("GW2VR ", "Render state ", "Geometry ", "Starting third-person ",
                               "Programs ", "VR capture stopped.", "Depth fallback.", "Stereo window ")):
            continue
        try:
            time = datetime.fromisoformat(match[1])
        except ValueError:
            continue
        if start := START.match(msg):
            if session is not None:
                yield session
            session = Session(start[1], time)
        else:
            if session is None:
                session = Session("unknown (log starts mid-session)", time)
            session.observe(time, msg)
    if session is not None:
        yield session


def records(paths):
    if len(paths) == 1 and paths[0].is_dir():
        root = paths[0]
        paths = [root / name for name in ("GW2VR.2.log", "GW2VR.1.log", "GW2VR.log")
                 if (root / name).is_file()]
    for path in paths:
        with path.open(encoding="utf-8-sig", errors="replace") as source:
            yield from source


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+", help="Add-on folder or log files in chronological order")
    parser.add_argument("--all", action="store_true", help="Include older sessions")
    args = parser.parse_args()
    try:
        latest = None
        for report in read(records(args.paths)):
            latest = report
            if args.all:
                print(*report.describe(), "", sep="\n")
        if latest is None:
            parser.error("No GW2VR session or capture records found.")
        if not args.all:
            print(*latest.describe(), sep="\n")
    except OSError:
        parser.error("Cannot read the requested logs. Check the source folder and try again.")
