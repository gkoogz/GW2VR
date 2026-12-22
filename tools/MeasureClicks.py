"""Measure physical presses in a local frame audit recorded with 'hand'.

Reconstruct world-space tip directions from paired source camera and seat
samples before the compositor. A change in these directions is observable
motion, not proof that the game picked the intended object. Report mouse
travel separately. Never treat missing depth or hidden frames as stability.
With --client WIDTH HEIGHT, compare GW2's hover at the actual press to
the source pixel on either side of it. A delayed frame may have been
acquired before the press but displayed after. Keep both timestamps.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from MeasureAim import angles, directions


def tips(path):
    """Rows with no draw or no registered depth keep their timestamps."""
    rows = []
    for line in path.read_text().splitlines():
        values = list(map(float, line.split()))
        if len(values) not in (3, 23) or values[2] != int(len(values) == 23):
            raise ValueError("Malformed tip record")
        rows.append(values if len(values) == 23 else values + [values[1]] + [0.] * 19)
    a = np.asarray(rows)
    if (not rows or not np.isfinite(a).all() or (np.diff(a[:, 1]) < 0).any()
            or (np.diff(a[:, 0]) != 1).any()):
        raise ValueError("Incomplete or unordered stereo trace")
    valid = a[:, 8] != 0
    ray = np.full((len(rows), 3), np.nan)
    if valid.any():
        samples = a[valid]
        camera, front, up, observer = samples[:, 11:].reshape(-1, 3, 4).transpose(2, 0, 1)
        data = dict(zip(("tx", "ty", "fx", "fy"), samples[:, [6, 7, 9, 10]].T))
        for key, vectors in (("c", camera), ("d", front), ("u", up)):
            for axis, component in zip("xyz", vectors.T):
                data[key + axis] = component
        ray[valid] = directions(data, samples[:, 8], observer)
    return a, ray


def press(axis, rows, ray, when, x, y, until):
    # Classify only from BEFORE the event. Filtering out the samples with
    # motion after down would silently exclude an unwanted cursor warp.
    offsets = np.abs(axis[:, 1:3] - (x, y)).max(axis=1)
    before = (axis[:, 0] >= when - 100) & (axis[:, 0] < when)
    after = (axis[:, 0] >= when) & (axis[:, 0] < until)
    pre = rows[:, 3] < when
    use = (rows[:, 3] >= when - 100) & (rows[:, 3] < until)
    measured = use & np.isfinite(ray[:, 0])
    prior = np.flatnonzero(measured & pre)
    following = np.flatnonzero(measured & ~pre)
    angle = None
    if len(prior) and len(following):
        # Include the first change across any missing samples.
        clip = ray[np.r_[prior[-1], following]]
        angle = round(float(angles(clip[1:], clip[:-1]).max()), 4)
    return dict(tick=when, stationary_before=bool(offsets[before].max() <= 3)
                if before.sum() >= 2 else None,
                max_client_delta_px=int(offsets[after].max()) if after.any() else None,
                peak_step_deg=angle, measured_after=len(following),
                hidden=int(np.sum(use & (rows[:, 2] == 0))),
                unpinned=int(np.sum(use & ~measured & (rows[:, 2] != 0))))


def concordance(rows, when, until, hover, client):
    def delta(r):
        if hover is None or min(hover) < 0 or not np.all((r[4:6] >= 0) & (r[4:6] < 1)):
            return None
        return int(np.abs(np.floor(r[4:6]*client)-hover).max())

    shown = rows[:, 2] == 1
    before = rows[shown & (rows[:, 1] < when) & (rows[:, 1] >= when-100)]
    # Do not count a repeated frame from the previous pose as the first
    # result after a button press. Missing evidence is distinct from zero.
    after = rows[shown & (rows[:, 3] >= when) & (rows[:, 1] >= when) & (rows[:, 1] < until)]
    return dict(hover_before_delta_px=delta(before[-1]) if len(before) else None,
                hover_after_delta_px=delta(after[0]) if len(after) else None,
                first_frame_ms=int(after[0, 1]-when) if len(after) else None)


def review(root, client=None):
    if client is not None and (len(client) != 2 or min(client) <= 0):
        raise ValueError("Invalid client size")
    axis = np.loadtxt(root / "axis.tsv", usecols=(0, 1, 2), ndmin=2)
    if not len(axis) or not np.isfinite(axis).all() or (np.diff(axis[:, 0]) < 0).any():
        raise ValueError("Missing or unordered physical positions")
    buttons = []
    pending = None
    for line in (root / "pointer.tsv").read_text().splitlines():
        row = line.split()
        if row[1] == "button":
            pending = None
            if row[4] in ("513", "515"):
                pending = row[4]
                buttons.append([int(row[0]), int(row[2]), int(row[3]), None])
        elif row[1] == "hoverAtPress" and pending == row[4]:
            if 0 <= int(row[0])-buttons[-1][0] <= 32:
                buttons[-1][-1] = (int(row[2]), int(row[3]))
            pending = None
    result = {}
    for path in sorted((root / "series").glob("*/tip.tsv")):
        rows, ray = tips(path)
        events = []
        for i, (when, x, y, hover) in enumerate(buttons):
            if rows[0, 1] <= when <= rows[-1, 1]:
                until = when + 141
                if i + 1 < len(buttons):
                    until = min(until, buttons[i + 1][0])
                event = press(axis, rows, ray, when, x, y, until)
                if client is not None:
                    event.update(concordance(rows, when, until, hover, client))
                events.append(event)
        result[path.parent.name] = events
    if not any(result.values()):
        raise ValueError("No left presses within a recorded hand series")
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("folder", type=Path)
    cli.add_argument("--client", type=int, nargs=2, metavar=("WIDTH", "HEIGHT"))
    args = cli.parse_args()
    print(json.dumps(review(args.folder, args.client), indent=2, allow_nan=False))
