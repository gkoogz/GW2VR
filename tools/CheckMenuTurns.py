"""Validate one stationary MenuTurnAudit sweep using only menu-turns.tsv."""
import argparse
import math
import statistics
from pathlib import Path


def angle(radians):
    return math.degrees(math.remainder(radians, math.tau))


def check_sweeps(rows):
    # Mirror MotionCheck::path. Use the scripted headings as the reference
    # even while the pose feed is reacquiring and reports a neutral value.
    keys = ((2400, 0), (4550, .96), (5900, .96), (9150, -.92), (10500, -.92),
            (14000, -2.99), (15400, -2.99), (19000, 0), (20300, 0))
    errors = []
    for (a, start), (b, end) in zip(keys, keys[1:]):
        span = [r for r in rows if a <= r[0] < b]
        for r in span:
            t = (r[0]-a)/(b-a)
            desired = start + (end-start)*t*t*(3-2*t)
            errors.append(abs(angle(r[11]-r[10]-desired)))
        if start == end:
            continue
        # A frozen camera that snaps to the target during a hold must fail.
        for fraction in (.25, .5, .75):
            target = start + (end-start)*fraction
            if not any(abs(angle(r[11]-r[10]-target)) <= 10 for r in span):
                raise ValueError(f"Skipped a heading during the turn starting at {a} ms")
    errors.sort()
    print(f"Yaw offset over turns and holds, median {statistics.median(errors):.2f} deg, "
          f"p95 {errors[int(.95*len(errors))]:.2f} deg, max {errors[-1]:.2f} deg")


def check(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    fields = "ms ready open shared hover tracking origin scale pose pitch desk camera tilt body status"
    if not lines or lines[0] != fields:
        raise ValueError("Expected a MenuTurnAudit recording")
    rows = []
    for line in lines[1:]:
        data = line.split(" ", 14)
        if len(data) != 15:
            raise ValueError("Incomplete sample")
        row = list(map(float, data[:14]))
        if not all(map(math.isfinite, row)) or (rows and rows[-1][0] >= row[0]):
            raise ValueError("Invalid direction or time")
        rows.append(row)
    if not rows or rows[0][0] > 500 or rows[-1][0] < 20100:
        raise ValueError("Incomplete sweep")
    if max(b[0]-a[0] for a, b in zip(rows, rows[1:])) > 250:
        raise ValueError("A sample gap exceeds the camera freshness limit")
    origin, scale = rows[0][6:8]
    if origin not in (0, 2) or any(r[6:8] != [origin, scale] for r in rows):
        raise ValueError("Unexpected camera mode or scale change")
    # Wait 200 ms after the overlay opens and again after pointer placement.
    # Aligned holds have no tracking pulses. Check the game camera directly.
    opened = [r for r in rows if r[0] >= 1300]
    pointed = [r for r in rows if r[0] >= 1910]
    print(f"{'Orbit' if origin == 2 else 'Fixed'} at {scale:.0%}, "
          f"{len(opened)} open samples, {len(pointed)} with the pointer over Settings")
    if any(r[1:4] != [1, 1, 1] for r in opened) or any(r[4] != 1 for r in pointed):
        raise ValueError("Lost world, Settings, shared input or pointer hover")
    if any(abs(angle(r[i] - rows[0][i])) > .5 for r in rows for i in (10, 13)):
        raise ValueError("Desk or character turned during the stationary sweep")
    check_sweeps(pointed)
    # Check against the scripted pose. Comparing two observed angles alone
    # would also pass if the head and camera both got stuck facing forward.
    # Fixed can deliberately lead the visible edge by up to eight degrees.
    lead = 8 if origin == 0 else 0
    for start, end, target in ((5000, 5800, .96), (9650, 10400, -.92),
                               (14500, 15350, -2.99), (19600, 20200, 0)):
        hold = [r for r in pointed if start < r[0] < end]
        if len(hold) < 3:
            raise ValueError("Missing settled samples")
        head = statistics.median(angle(r[8] - target) for r in hold)
        camera = statistics.median(angle(r[11] - r[10] - target) for r in hold)
        print(f"Target {angle(target):7.2f} deg, median headset error {head:+.2f}, "
              f"camera offset {camera:+.2f}")
        if abs(head) > 1 or abs(camera) > 2 + (lead if target else 0):
            raise ValueError("Headset or game camera missed a settled heading")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, nargs="+")
    for recording in parser.parse_args().recording:
        try:
            check(recording)
        except (OSError, ValueError) as error:
            raise SystemExit(str(error)) from error
