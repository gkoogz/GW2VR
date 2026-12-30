"""Summarize the most recent GW2VR launch from the ordinary text logs.

No sampling, game access, absolute dates, raw lines or names in the report.
Use with a folder containing the logs or with log files oldest first.
"""
from __future__ import annotations

from argparse import ArgumentParser
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
import re

from RecoveryReport import LOG, START, VIEW, records


TOTALS = re.compile(r"XR totals at (\d+) ms\. Nonempty frames (\d+), "
                    r"projection pairs (\d+), both-eye pixels (\d+)\.")
SIZE = re.compile(r"OpenXR stereo active at (\d+) x (\d+) per eye\.")
SCENE = re.compile(r"Geometry (\d+)\. Eligible (\d+), unfamiliar \d+, staged (\d+),")
MEMORY = re.compile(r"VR resources \(MiB\)\..*? adapter local (\d+) / budget (\d+),")
SIM = re.compile(r"Timing (?:worker|direct|Depth)\. Take \d+,")
STOP = ("Starting third-person capture", "VR capture stopped.", "Depth fallback.",
        "Back in the live world after ", "Geometry acknowledged ", "Geometry retrying ",
        "Geometry waiting for stable projection ", "Head thread off for this VR session.",
        "Head thread on for this VR session.")


@dataclass
class Launch:
    version: str
    start: datetime
    simulated: bool = False
    rows: list = field(default_factory=list)
    rejected: int = 0
    size_mismatches: int = 0
    last_mismatch: tuple = ()
    world: bool = False
    mode: str = ""
    size: tuple = ()
    previous: tuple = ()
    geometry: tuple = ()
    memory: tuple = ()
    last: int = 0

    def cut(self):
        self.previous = self.geometry = self.memory = ()

    def observe(self, time, msg):
        at = round((time - self.start).total_seconds() * 1000)
        if at < self.last:
            self.cut()
        self.last = at
        if SIM.match(msg) or msg.startswith("Source supply "):
            self.simulated = True
        if msg.startswith("Game phase "):
            self.world = msg.startswith("Game phase world, ") and ", own link 1," in msg
            self.cut()
        elif msg.startswith("Render state "):
            self.cut()
            v = VIEW.match(msg)
            self.mode = ""
            if v and v[1] in ("depth", "fixed", "orbit") and v[3] == "0":
                self.mode = v[1] + ("-thread" if v[5] == "1" else "-direct")
            # The game reports dimensions only when they change or the
            # XR session restarts. Closing the map can keep the same size.
            if not v or v[1] == "off":
                self.size = ()
        elif msg.startswith(STOP):
            self.cut()
        elif msg.startswith("OpenXR stereo active"):
            self.cut()
            size = SIZE.match(msg)
            self.size = tuple(map(int, size.groups())) if size else ()
            if self.size and min(self.size) == 0:
                self.size = ()
        elif self.world and self.mode and self.size:
            if msg.startswith("VR resources "):
                m = MEMORY.match(msg)
                self.memory = (at, int(m[1]), int(m[2])) if m else ()
            elif msg.startswith("XR totals "):
                m = TOTALS.match(msg)
                self.submit(at, tuple(map(int, m.groups())) if m else ())
            elif msg.startswith("Geometry ") and not self.mode.startswith("depth"):
                if m := SCENE.match(msg):
                    self.capture(at, int(m[1]), int(m[2]), int(m[3]))

    def submit(self, at, current):
        old = self.previous
        self.previous = (at, *current) if current else ()
        if not old:
            return
        if not current:
            self.rejected += 1
            self.cut()
            return
        ms, frames, projections, pixels = (b - a for a, b in zip(old[1:], current))
        w, h = self.size
        # The interval timer is monotonic. Use the wall clock only to
        # reject discontinuities and stale memory samples.
        if (not 9000 <= ms <= 12000 or abs(at - old[0] - ms) > 500
                or frames < 0 or not 0 <= projections <= frames or pixels < 0):
            self.rejected += 1
            self.geometry = ()
            return
        if projections and w * h > 0 and pixels == 2 * w * h * projections:
            usage = self.memory[1:] if self.memory and 0 <= at - self.memory[0] < 500 else ()
            self.rows.append((at, self.mode, self.size, "XR", ms,
                              frames * 1000 / ms, projections * 1000 / ms, usage))
        else:
            if projections:
                self.size_mismatches += 1
                self.last_mismatch = (2 * w * h, pixels / projections)
            self.rejected += 1
            self.geometry = ()

    def capture(self, at, serial, eligible, staged):
        old = self.geometry
        self.geometry = (at, serial)
        if not old:
            return
        ms = at - old[0]
        if not 9000 <= ms <= 12000 or serial <= old[1]:
            self.rejected += 1
            return
        self.rows.append((at, self.mode, self.size, "Serial", ms,
                          (serial - old[1]) * 1000 / ms, eligible, staged))

    def describe(self):
        kind = "simulator markers found" if self.simulated else "no simulator markers found"
        yield f"GW2VR {self.version} | {kind} | {len(self.rows)} intervals | {self.rejected} excluded"
        yield "XR counts submissions. Serial includes captures that may never have been shown."
        if self.size_mismatches:
            expected, seen = self.last_mismatch
            yield (f"Excluded {self.size_mismatches} size mismatches. Last both-eye pixels "
                   f"per projection expected {expected}, measured {seen:.1f}.")
        for at, mode, (w, h), group, ms, a, b, c in self.rows:
            if group == "XR":
                result = f"submitted/s {a:.2f} projected/s {b:.2f}"
                if c:
                    result += f" adapter MiB {c[0]}/{c[1]}"
            else:
                result = f"serial/s {a:.2f} ending sample eligible {b} staged {c}"
            yield f"{at / 1000:9.2f}s {mode:13s} {w}x{h} {ms / 1000:.2f}s  {result}"


def launches(lines):
    current = None
    for line in lines:
        if not (m := LOG.match(line)):
            continue
        try:
            time = datetime.fromisoformat(m[1])
        except ValueError:
            continue
        if start := START.match(m[2]):
            if current is not None:
                yield current
            current = Launch(start[1], time)
        elif current is not None:
            current.observe(time, m[2])
    if current is not None:
        yield current


def latest(lines):
    result = None
    for result in launches(lines):
        pass
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--all", action="store_true", help="Show each launch separately, oldest first")
    args = parser.parse_args()
    result = None
    try:
        for result in launches(records(args.paths)):
            if args.all:
                print(*result.describe(), "", sep="\n")
    except OSError:
        parser.error("Cannot read the requested logs.")
    if result is None:
        parser.error("No launch found. Include the previous log if the file rotated.")
    if not args.all:
        print(*result.describe(), sep="\n")
