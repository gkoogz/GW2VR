"""Summarize the most recent GW2VR launch from the ordinary text logs.

No sampling, game access, absolute dates, raw lines or names in the report.
Use with a folder containing the logs or with log files oldest first.
"""
from __future__ import annotations

from argparse import ArgumentParser
from dataclasses import dataclass, field
from datetime import datetime
import json
from pathlib import Path
import re
from statistics import median

from RecoveryReport import LOG, START, VIEW, records


TOTALS = re.compile(r"XR totals at (\d+) ms\. Nonempty frames (\d+), "
                    r"projection pairs (\d+), both-eye pixels (\d+)\.")
STAGE = re.compile(r" Menu and travel pairs (\d+)\.$")
DELIVERY = re.compile(
    r"World totals at (\d+) ms\. Views (\d+), fresh (\d+), scenes (\d+), age sum (\d+) ms, "
    r"eased (\d+)/(\d+), missed (\d+)\. Worker ([01]), eye (\d+)x(\d+), "
    r"period (\d+\.\d+), span (\d+\.\d+), cost fraction (\d+\.\d+), "
    r"interval (\d+\.\d+), latency (\d+\.\d+), warp (\d+\.\d+) ms\.")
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
    delivered: tuple = ()
    geometry: tuple = ()
    memory: tuple = ()
    last: int = 0
    sections: list = field(default_factory=list)
    last_pair: int | None = None
    mixed: int = 0
    # Independent of the stable-period estimator. A changing reported
    # period is a result that can matter most in slow sections.
    exposures: list = field(default_factory=list)
    visible: bool = True
    span_id: int = 0
    transition_errors: int = 0
    stage: int | None = None
    stage_cuts: int = 0

    def cut(self):
        self.span_id += 1
        self.previous = self.geometry = self.memory = self.delivered = ()
        self.last_pair = None

    def observe(self, time, msg):
        at = round((time - self.start).total_seconds() * 1000)
        if at < self.last:
            self.cut()
        self.last = at
        if msg.startswith(("Guild Wars 2 is in the background.", "Focus returned after ")):
            self.span_id += 1
            self.visible = msg.startswith("Focus returned after ")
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
                stage = STAGE.search(msg)
                self.stage = int(stage[1]) if stage else None
                self.submit(at, tuple(map(int, m.groups())) if m else ())
            elif msg.startswith("World totals ") and not self.mode.startswith("depth"):
                m = DELIVERY.fullmatch(msg)
                self.world_delivery(at, m)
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

    def world_delivery(self, at, match):
        # The XR and scene rows share a monotonic stamp. Do not infer
        # delivered views from a capture ID or cross a change of worker.
        old = self.delivered
        self.delivered = ()
        if not match or not self.previous or int(match[1]) != self.previous[1]:
            return
        counters = tuple(map(int, match.groups()[:8]))
        worker, w, h = map(int, match.groups()[8:11])
        period, span, fraction, interval, latency, warp = map(float, match.groups()[11:])
        if (worker != self.mode.endswith("-thread") or min(w, h) <= 0 or
                not 1 < period < 100 or not 0 <= fraction <= 1):
            return
        self.delivered = (at, counters, period, self.previous[3], (w, h), self.span_id, self.stage)
        if not old:
            return
        crossing = abs(old[2] - period) > .05 * period
        ms, views, fresh, scenes, age, light, heavy, missed = (
            b - a for a, b in zip(old[1], counters))
        if (not 9000 <= ms <= 12000 or abs(at - old[0] - ms) > 500 or
                not 0 < views <= self.previous[3] - old[3] or
                not 0 <= fresh <= views or not 0 <= scenes <= views or
                min(age, light, heavy, missed) < 0 or light + heavy > views or
                not self.rows or self.rows[-1][3] != "XR" or
                self.rows[-1][4] != ms or abs(self.rows[-1][0] - at) > 500):
            if crossing:
                self.transition_errors += 1
            else:
                self.rejected += 1
            return
        # A held loading image can appear between two world reports.
        # .31 provides the separate counter. Do not silently count that
        # time as normal play. In older logs both stamps are unknown.
        if self.stage != old[6]:
            self.stage_cuts += 1
        elif self.visible and self.span_id == old[5] and old[4] == (w, h):
            # Tie both endpoints to this XR pair. No absolute time, map,
            # user activity or device identity is retained in the output.
            self.exposures.append(dict(
                span=self.span_id, endMs=at, mode=self.mode, xrEye=self.size, worldEye=(w,h),
                periodStartMs=old[2], periodEndMs=period, changed=old[2] != period,
                elapsedMs=ms, projections=self.previous[3]-old[3], views=views,
                fresh=fresh, scenes=scenes, ageSumMs=age, easedViews=light,
                fullEaseViews=heavy, missedSteps=missed, sampledSpanMs=span,
                sampledWaitMs=interval, sampledFraction=fraction, sampledLatencyMs=latency,
                sampledWarpMs=warp))
        if crossing:
            return
        info = (age / views, 100 * light / views, 100 * heavy / views, missed,
                period, span, fraction, interval, latency, warp)
        self.rows.append((at, self.mode, (w, h), "World", ms,
                          scenes * 1000 / ms, fresh * 1000 / ms, info))
        # An explicit state or game phase, a missed report, or changed
        # refresh/eye dimensions separates two runs even if they later
        # return to identical settings. Never divide by time spent paused.
        if old[4] != (w, h) or old[2] != period:
            self.mixed += 1
            self.last_pair = None
            return
        key = (self.mode, self.size, (w, h), period)
        if not self.sections or self.last_pair != old[1][0] or self.sections[-1][0] != key:
            self.sections.append((key, []))
        self.sections[-1][1].append((ms, self.rows[-2][6], self.rows[-1][6],
                                     self.rows[-1][5], info[0], info[1], info[2], missed, span,
                                     interval, views, heavy))
        self.last_pair = counters[0]

    def cadence(self):
        """Count outcomes on either side of a change without assigning a refresh rate."""
        report = dict(version=self.version, simulatorMarkers=self.simulated,
                      rejectedRecords=self.rejected, rejectedTransitions=self.transition_errors,
                      intervals=self.exposures)
        if self.stage is not None or self.stage_cuts:
            report["menuAndTravelCuts"] = self.stage_cuts
        return report

    def summary(self):
        """Pair the two clocks only inside an uninterrupted True VR exposure."""
        def distribution(values):
            return [round(f(values), 2) for f in (min, median, max)] if values else None
        sections = []
        for (mode, xr, world, period), samples in self.sections:
            ms, pairs, fresh, scenes, ages, light, heavy, missed, spans, waits, views, full = zip(*samples)
            # Both are end samples. A ratio is defined only when both
            # clocks have cost evidence. Don't divide the two medians.
            ratios = [b / a for a,b in zip(spans, waits) if a > 0 and b > 0]
            sections.append(dict(mode=mode, xrEye=xr, worldEye=world, periodMs=period,
                                 intervals=len(samples), observedMs=sum(ms),
                                 projectionsPerSec=distribution(pairs), freshPerSec=distribution(fresh),
                                 scenesPerSec=distribution(scenes), meanAgeMs=distribution(ages),
                                 easedPct=distribution(light), fullEasePct=distribution(heavy),
                                 fullyEased=sum(a == b for a,b in zip(views, full)),
                                 missedSteps=sum(missed), sampledSpanMs=distribution(spans),
                                 sampledIntervalMs=distribution(waits), ratios=len(ratios),
                                 intervalToSpan=distribution(ratios)))
        return dict(version=self.version, simulatorMarkers=self.simulated,
                    rejectedRecords=self.rejected, mixedIntervals=self.mixed,
                    distribution=['minimum', 'median', 'maximum'], segments=sections)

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
        if any(row[3] == "World" for row in self.rows):
            yield ("World counts displayed changes. Age and pacing shares cover the interval. "
                   "Eye size and GPU timings are end samples.")
        if self.size_mismatches:
            expected, seen = self.last_mismatch
            yield (f"Excluded {self.size_mismatches} size mismatches. Last both-eye pixels "
                   f"per projection expected {expected}, measured {seen:.1f}.")
        for at, mode, (w, h), group, ms, a, b, c in self.rows:
            if group == "XR":
                result = f"submitted/s {a:.2f} projected/s {b:.2f}"
                if c:
                    result += f" adapter MiB {c[0]}/{c[1]}"
            elif group == "World":
                age, light, heavy, missed, period, span, fraction, interval, latency, warp = c
                result = (f"world/s {a:.2f} fresh/s {b:.2f} mean age {age:.1f} ms "
                          f"pressure 1/2 {light:.1f}%/{heavy:.1f}% missed {missed} period {period:.2f} ms "
                          f"span {span:.2f} fraction {fraction:.3f} interval {interval:.2f} "
                          f"latency {latency:.2f} warp {warp:.2f} ms")
            else:
                result = f"serial/s {a:.2f} ending sample eligible {b} staged {c}"
            yield f"{at / 1000:9.2f}s {mode:13s} {w}x{h} {ms / 1000:.2f}s  {result}"


def launches(lines):
    current = None
    for line in lines:
        if not (m := LOG.match(line.rstrip("\r\n"))):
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
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--segments", action="store_true", help="One JSON line per launch, stable True VR intervals only")
    choice.add_argument("--cadence", action="store_true", help="Foreground True VR pairs, retaining and marking changes in reported period")
    args = parser.parse_args()
    def report(result):
        if args.segments or args.cadence:
            print(json.dumps(result.cadence() if args.cadence else result.summary(), allow_nan=False))
        else:
            print(*result.describe(), sep="\n")
            if args.all:
                print()
    result = None
    try:
        for result in launches(records(args.paths)):
            if args.all:
                report(result)
    except OSError:
        parser.error("Cannot read the requested logs.")
    if result is None:
        parser.error("No launch found. Include the previous log if the file rotated.")
    if not args.all:
        report(result)
