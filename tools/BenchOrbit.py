"""Read the closed simulator's orbit handoffs. No input or game access.

The observation is a necessary timing check, never a causal latency or delivery
measurement. A camera can keep moving after the initiating drag or an earlier
motion. Count every request, even if its controller recovered and started over.
"""
from collections import Counter
from dataclasses import dataclass
import hashlib
import re
from statistics import median

from BenchEvidence import require
from BenchLab import plain, sha
from MotionTiming import read, percentile

END = ("pending", "signal", "refused", "capture-lost", "unanswered", "recovered",
       "interrupted", "manual", "new-estimate", "replaced", "stopped", "send-failed")
HZ = 1_000_000_000
INTERIOR = (8, 26)


@dataclass(frozen=True)
class Attempt:
    number: int
    press: int
    returned: int
    captured: int
    move: int
    sent: int
    finish: int
    retries: int
    flags: int
    end: int

    def check(self, i, previous):
        require(self.number == i and 0 < self.end < len(END) and self.retries <= 2 and self.flags <= 31,
                "Orbit attempt identity, outcome or flags")
        require(0 < self.press <= self.finish < 2**63 and self.press >= previous,
                "Overlapping or reversed orbit timestamps")
        require(self.press <= self.returned <= self.finish or
                (not self.returned and self.end == 10 and not self.captured),
                "Missing or unordered press return")
        require(not self.captured or self.returned <= self.captured <= self.finish,
                "Capture outside request")
        require(not self.move or 0 < self.captured <= self.move <= self.finish, "Move before capture")
        require(not self.sent or 0 < self.move <= self.sent <= self.finish, "Send outside movement")
        require((not self.move or self.sent or self.end == 11) and
                (self.end not in (1, 4) or self.sent) and
                (self.end != 11 or (self.move and not self.sent)) and
                (self.end != 2 or (self.finish == self.returned and not self.captured and not self.retries)) and
                (not self.flags or self.captured) and (not self.flags & 8 or self.end == 1),
                "Impossible orbit outcome")


def parse(raw, take):
    require(0 < len(raw) <= 65536 and raw.endswith(b"\n"), "Invalid orbit clock length or trailer")
    lines = raw.decode("ascii").splitlines()
    require(2 <= len(lines) <= 258 and lines[0] == f"orbit-clock-v1 {take} {HZ}" and
            lines[-1] == f"end {len(lines)-2} 0", "Orbit clock take, frequency, count or overflow")
    records = []
    for i, line in enumerate(lines[1:-1], 1):
        require(re.fullmatch(r"[0-9]{1,19}( [0-9]{1,19}){9}", line), "Invalid orbit timing row")
        r = Attempt(*map(int, line.split()))
        r.check(i, records[-1].finish if records else 0)
        records.append(r)
    return records


def read_clock(path, take):
    path = plain(path)
    require(path.stat().st_size <= 65536, "Oversize orbit clock")
    raw = path.read_bytes()
    return parse(raw, take), hashlib.sha256(raw).hexdigest()


def interior(data):
    start, stop = INTERIOR
    chosen = [r for r in data if start <= r["s"] < stop]
    require(len(chosen) >= 2 and chosen[0]["s"] < start+.1 and chosen[-1]["s"] > stop-.1,
            "Missing interior of desktop experiment")
    require(all(a["submit"] < b["submit"] and a["s"] <= b["s"] and a["scene"] <= b["scene"]
                for a, b in zip(chosen, chosen[1:])), "Reversed clock or scene")
    return chosen


def steady(data):
    rows = interior(data)
    changes = [b for a, b in zip(rows, rows[1:]) if b["scene"] != a["scene"]]
    require(changes, "No scene updates")
    # Count a partial edge interval only when it alone already exceeds 83 ms.
    first, last = rows[0]["submit"], rows[-1]["submit"]
    times = [first] + [c["submit"] for c in changes] + [last]
    intervals = [b-a for a, b in zip(times, times[1:])]
    return dict(windowSeconds=list(INTERIOR), elapsedMs=round(last-first, 4),
                submissionsHz=round((len(rows)-1)*1000/(last-first), 3),
                scenesHz=round(len(changes)*1000/(last-first), 3),
                first50Ms=round(median(r["submit"]-r["sdBegan"] for r in changes), 3),
                holdsOver83=sum(v > 83 for v in intervals),
                lastPartialOver83=intervals[-1] > 83, maxObservedHoldMs=round(max(intervals), 3))


def cadence(data, jobs, expected, *, period=22):
    rows = interior(data)
    first,last = rows[0]["submit"],rows[-1]["submit"]
    world = sorted((j for j in jobs if not j["eye"] and first<=j["issued"]<last),
                   key=lambda r:r["issued"])
    require(expected in (0,period) and len(world)>=2 and
            all(j["limit"]==expected for j in world), "Missing or mixed issue period")
    steps = [b["issued"]-a["issued"] for a,b in zip(world,world[1:])]
    require(min(steps)>0,"Overlapping source jobs")
    count = sum(abs(dt-period)<=2 for dt in steps)
    # period() is a setting. inWorld, !mapPaused and spare time still
    # govern whether the test actually sleeps. Check the observed pressure.
    # A missing or heavily thinned trace must not confirm its own cadence.
    enough = len(steps)>=100 and world[0]["issued"]<=first+100 and world[-1]["issued"]>=last-100 and max(steps)<=250
    applied = (count*20 >= 19*len(steps)) if expected else (count*20 <= len(steps))
    return dict(period=expected, steps=len(steps), matched=count,
                nearTargetPct=round(100*count/len(steps),2), observed=enough and applied)


def bracket(n, intervals, minimum=12):
    # Count unclean attempts first at zero and then at infinity. Use the
    # outer middle ranks so an exact 50/50 split never implies a verdict.
    if len(intervals)<minimum or not n:
        return "INSUFFICIENT"
    unknown=n-len(intervals)
    require(unknown>=0,"Excess signals")
    low=sorted([0.]*unknown+[x for x,_ in intervals])[(n-1)//2]
    high=sorted([float("inf")]*unknown+[y for _,y in intervals])[n//2]
    return "LATE" if low>23. else "ON TIME" if high<=23. else "UNRESOLVED"


def observations(attempts, data):
    rows = interior(data)
    lo, hi = (round(row["submit"]*1e6) for row in (rows[0], rows[-1]))
    # Select on press alone. Never throw away an unanswered request near
    # the end or count an earlier request just because its answer is here.
    selected = [r for r in attempts if lo <= r.press < hi]
    finished = [r for r in selected if r.end == 1 and r.finish < hi]
    elapsed = lambda later, earlier: round((later-earlier)/1e6, 6)
    stats = Counter(END[r.end] for r in selected)
    return dict(allAttempts=len(attempts), inWindow=len(selected), outcomes=dict(stats),
                crossedRight=sum(r.finish >= hi for r in selected),
                crossedLeft=sum(r.press < lo <= r.finish for r in attempts),
                flags=dict((label, sum(bool(r.flags & bit) for r in selected))
                           for bit, label in [(1,"beforeCapture"),(2,"beforeSend"),(4,"foreign"),(8,"sameTick"),(16,"unwatched")]),
                retried=sum(r.retries > 0 for r in selected),
                cleanSignals=sum(not (r.flags or r.retries) for r in finished),
                # Lower and upper bounds of the *handoff to next observed
                # threshold*, not of input delivery to or from the wearer.
                signals=[dict(pressToCapture=elapsed(r.captured, r.press),
                              captureToOffer=elapsed(r.move, r.captured),
                              offerToSignal=[elapsed(r.finish, r.sent), elapsed(r.finish, r.move)],
                              pressToSignal=elapsed(r.finish, r.press),
                              suspect=bool(r.flags or r.retries)) for r in finished])


def review(folder, take, info):
    records, digest = read_clock(folder/f"orbitclock-{take:02}.tsv", take)
    p = plain(folder/f"pace-{take:02}.tsv")
    require(sha(p) == info["sha256"], "Timing changed since verification")
    data = read(p)
    require(sha(p) == info["sha256"], "Timing changed during review")
    require(all((data[0]["submit"]-1000)*1e6 <= r.press and
                r.finish <= (data[-1]["submit"]+1000)*1e6 for r in records),
            "Orbit and display clocks or takes differ")
    from CopyTiming import read as jobs
    cp=plain(folder/f"copytime-{take:02}.tsv")
    stamps=info["timing"]
    require(sha(cp)==stamps["jobsSha256"],"Job evidence changed")
    actual=cadence(data,jobs(cp),stamps["desktopLimit"])
    require(sha(cp)==stamps["jobsSha256"],"Job evidence changed during review")
    return dict(sha256=digest, steady=steady(data), cadence=actual, **observations(records, data))


def gates(takes):
    require("".join(t["arm"] for t in takes) in ("ABBA","BAAB"), "Unbalanced orbit trial")
    arms = {key:[t["orbitTiming"] for t in takes if t["arm"]==key] for key in "AB"}
    holds = {k:[x["steady"]["holdsOver83"] for x in arm] for k, arm in arms.items()}
    pressure = all(x["cadence"]["observed"] and x["cadence"]["period"]==(22 if key=="B" else 0)
                   for key,arm in arms.items() for x in arm)
    queue = ("UNRESOLVED" if not pressure or max(holds["A"])>3 else
             "REJECT" if max(holds["B"])>3 else "WITHIN LIMIT")
    timing = {}
    for key, arm in arms.items():
        n = sum(x["inWindow"] for x in arm)
        hits = [s for x in arm for s in x["signals"] if not s["suspect"]]
        # If a request is missing, interrupted, retried or contaminated
        # it cannot be evidence for a quick handoff. Keep it in the count.
        comparable = all(x["cleanSignals"] for x in arm) and pressure
        result = bracket(n,[h["offerToSignal"] for h in hits]) if comparable else "INSUFFICIENT"
        upper = [h["offerToSignal"][1] for h in hits]
        by = sum(x<=23 for x in upper)
        timing[key] = dict(attempts=n, clean=len(hits), within23=by,
                           upperMedianClean=round(median(upper),3) if upper else None,
                           upperP90Clean=round(percentile(upper,.90),3) if upper else None,
                           observation=result)
    return dict(holds=holds, holdGate=queue, observedCadence=pressure, timing=timing,
                conclusion="DIAGNOSTIC ONLY. Offer to observed threshold. Causation and input delivery unknown.")
