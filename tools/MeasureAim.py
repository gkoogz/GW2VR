"""Recover pointer motion from an optional simulator pointer-study trace.

With pointer-motion, compare two sets of moving probes on the same inputs.

Use the audit root containing mouse-rays.tsv and series/01/pairs.tsv.
These are imaginary picks on the real desktop depth. They send no clicks.
Report angles relative to the stationary virtual seat, before projection
to each eye. Compare each held pointer with live depth at the SAME pixel.
"""
import argparse
import json
from pathlib import Path
import numpy as np


def directions(rows, depth, observer):
    def xyz(prefix):
        return np.column_stack([rows[prefix+k] for k in "xyz"])

    forward, up = xyz("d"), xyz("u")
    right = np.cross(up, forward)
    if (np.max(np.abs(np.linalg.norm(right, axis=1)-1)) > .001
            or np.max(np.abs(np.linalg.norm(forward, axis=1)-1)) > .001
            or np.max(np.abs(np.linalg.norm(up, axis=1)-1)) > .001):
        raise ValueError("Bad camera basis")
    ray = (forward + right*((rows["tx"]-.5)*2*rows["fx"])[:, None]
           + up*((.5-rows["ty"])*2*rows["fy"])[:, None])
    inverse = np.divide(1., depth, out=np.zeros_like(depth), where=depth > 0)
    world = ray + (xyz("c")-observer)*inverse[:, None]
    lengths = np.linalg.norm(world, axis=1)
    if np.min(lengths) < 1e-6:
        raise ValueError("Contact at observer")
    return world / lengths[:, None]


def summaries(v):
    return [round(float(x), 5) for x in np.quantile(v, [.5, .95, .99, 1])]


def angles(a, b):
    chord = np.linalg.norm(a-b, axis=1)
    return np.degrees(2*np.arcsin(np.clip(.5*chord, 0, 1)))


def measure(raw, pairs, warmup=700, moving=False, common=None):
    if (len(raw) < 10 or len(pairs) < 10 or np.any(np.diff(pairs["tick"]) < 0)
            or not np.isfinite(raw.view(float)).all() or not np.isfinite(pairs.view(float)).all()):
        raise ValueError("Missing or invalid trial")
    if max(np.ptp(pairs[k]) for k in "xyz") > .01 or np.ptp(np.unwrap(pairs["desk"])) > .001:
        raise ValueError("Hold the character and virtual seat still")
    ids = raw["id"]
    first = raw["first"] if "first" in raw.dtype.names else np.ones_like(ids)
    restart = np.diff(first) != 0
    if (first[0] != 1 or np.any(first[1:][restart] != ids[1:][restart])
            or np.any((raw["measured"] > 0) & (raw["measured"] < first))):
        raise ValueError("Depth crossed a cursor restart")
    if (np.any(ids != np.arange(1, len(raw)+1)) or np.any(raw["measured"] % 1)
            or np.any(raw["measured"] < 0) or np.any(raw["measured"] >= ids)
            or np.any((np.diff(raw["measured"]) < 0) & ~restart)
            or np.any(np.diff(raw["tick"]) < 0) or np.any(raw["metres"] < 0)
            or (not moving and any(np.ptp(raw[k]) > .00001 for k in ("x", "y")))
            or any(np.min(raw[k]) < 0 or np.max(raw[k]) >= 1 for k in ("tx", "ty", "x", "y"))):
        raise ValueError("Bad sample serial or mouse position")
    # Several ticks may see the same asynchronous response. Use it only
    # once and match by submission number, never by time or row offset.
    samples, index = np.unique(raw["measured"], return_index=True)
    present = samples > 0
    source = samples[present].astype(int)-1
    # The game thread can finish a few ticks after the last eye pair.
    # Interpolating beyond that frame would silently recycle the last pose.
    within = (raw["tick"] >= pairs["tick"][0]) & (raw["tick"] <= pairs["tick"][-1])
    valid = (raw["ms"][source] >= warmup) & within[source]
    if common is not None:
        valid &= np.isin(samples[present], common)
    rows = raw[source[valid]]
    if len(rows) < 10:
        raise ValueError("Insufficient completed probes")
    z = raw["metres"][index[present][valid]]
    anchor = rows["pinned"] if "pinned" in rows.dtype.names else np.zeros_like(z)
    observer = np.column_stack([np.interp(rows["tick"], pairs["tick"], pairs[k]) for k in "xyz"])
    live = directions(rows, z, observer)
    shown = rows.copy()
    if "tipX" in rows.dtype.names:
        # Subpixel projection is legal only inside the same hover cell.
        for field, tip_name, size in [("tx", "tipX", "w"), ("ty", "tipY", "h")]:
            # Match the float multiply in PointerContact::at. Repeating
            # it in double can change the pick at exact pixel boundaries.
            def pixel(key):
                return np.floor(np.multiply(rows[key], rows[size], dtype=np.float32))
            if np.any(rows[size] <= 0) or np.any(pixel(field) != pixel(tip_name)):
                raise ValueError("The displayed contact moved off its game pixel")
            shown[field] = rows[tip_name]
    tip = directions(shown, np.where(anchor != 0, anchor, z), observer)
    # A skip cannot be reported as the nominal one-tick change.
    adjacent = (np.diff(rows["id"]) == 1) & (np.diff(first[source[valid]]) == 0)
    if adjacent.sum() < 5:
        raise ValueError("No consecutive samples")

    def summary(t):
        step = angles(t[1:], t[:-1])[adjacent]
        if moving:
            # A unit-depth projection has directions (x, y, 1). The
            # length of a line on that plane bounds its angular travel
            # in radians, including across the optical centre.
            delta = np.column_stack([np.diff(rows[k])*2*rows[f][1:]
                                     for k, f in (("x", "fx"), ("y", "fy"))])
            budget = np.degrees(np.linalg.norm(delta, axis=1))[adjacent]
            excess = np.maximum(0, step-budget)
            return dict(step_deg=summaries(step), excess_deg=summaries(excess),
                        excess_above_half_degree=int((excess > .5).sum()))
        center = np.median(t, axis=0)
        center /= np.linalg.norm(center)
        shift = angles(t, center)
        return dict(offset_deg=summaries(shift), step_deg=summaries(step),
                    jumps_above_half_degree=int((step > .5).sum()))

    difference = angles(tip, live)
    eligible = (raw["ms"] >= warmup) & within
    return dict(restarts=int(np.sum(restart & eligible[1:])), sampled=len(z), submitted=int(eligible.sum()),
                adjacent=int(adjacent.sum()), pinned=int((anchor != 0).sum()),
                difference_deg=summaries(difference),
                mismatch_above_half_degree=int((difference > .5).sum()),
                direct=summary(live), displayed=summary(tip))


def review(path):
    raw = np.genfromtxt(path/"mouse-rays.tsv", names=True)
    pairs = np.genfromtxt(path/"series/01/pairs.tsv", names=True)
    if set(raw["k"]) not in (set(range(9)), set(range(27))):
        raise ValueError("Incomplete grid")
    probes = [measure(raw[raw["k"] == k], pairs) for k in range(9)]
    results = dict(quantiles=[50, 95, 99, 100],
                   yaw_span_deg=round(float(np.degrees(np.ptp(np.unwrap(pairs["yaw"])))), 3),
                   probes=probes)
    if len(set(raw["k"])) == 27:
        def path(k):
            return raw[raw["k"] == k]
        common = {}
        if "first" in raw.dtype.names:
            for k in range(9, 18):
                if not np.array_equal(path(k)["first"], path(k+9)["first"]):
                    raise ValueError("Unpaired cursor restarts")
        for k in range(9, 18):
            for name in ("x", "y", "id", "tick", "fx", "fy", "ms"):
                if not np.array_equal(path(k)[name], path(k+9)[name]):
                    raise ValueError("Unpaired movement traces")
            common[k] = common[k+9] = np.intersect1d(path(k)["measured"], path(k+9)["measured"])
        results["motion"] = {
            mode: [measure(path(k), pairs, moving=True, common=common[k]) for k in range(start, start+9)]
            for mode, start in (("desk", 9), ("source", 18))}
    return results


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("folder", type=Path)
    print(json.dumps(review(cli.parse_args().folder), indent=2, allow_nan=False))
