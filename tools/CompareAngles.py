"""Compare lighting across several camera positions around one stationary scene.

Use StudyWorld's incident studies from the same place and lighting. A second
view of a point is evidence only if its depth neighbourhood agrees. We report
both motion where no desktop image saw the point and error where at least two
desktop views show it. Counts are sampled rays, not unique objects or frames.
"""
from __future__ import annotations
import argparse
import json
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from CompareMotion import Frame, common_cases, eye_point
from CompareWorld import camera, change_camera, magnitude, project


def lookup(frame, points, desktop):
    """Classify a point without using candidate colours or candidate depth."""
    uv, distance, valid = project(points, frame.e, not desktop)
    color, depth = (frame.before, frame.z) if desktop else (frame.eye, frame.nz)
    h, w = depth.shape
    if h < 7 or w < 7:
        raise ValueError("depth image too small")
    x, y = np.rint(uv.clip(0, 1)*[w, h]-.5).astype(int).T
    valid &= (x > 2) & (x < w-3) & (y > 2) & (y < h-3) & (distance > .08)
    x, y = x.clip(2, w-3), y.clip(2, h-3)
    d = depth[y[:, None]+[0, -1, 0, 1, 0], x[:, None]+[0, 0, -1, 0, 1]]
    d = d*frame.e[5] if desktop else .08/np.maximum(d, 1.e-8)
    gap = np.maximum(.011*distance, .025) if desktop else np.maximum(.008*distance, .015)
    same = valid & (np.abs(d-distance[:, None]).max(axis=1) < gap)
    blocked = valid & (d.max(axis=1) < distance-2*gap)
    return same, blocked, ~valid, color[y, x], y, x


def witnesses(votes, origins):
    """Require a majority, a clean colour neighbourhood and a real baseline."""
    good = votes[:, :, 0] >= 0
    # Pick the most supported observation instead of trusting the first one.
    best = np.zeros(good.shape[1], dtype=np.int32)
    total = np.zeros((len(best), 3), dtype=np.int64)
    support = np.zeros(len(best), dtype=bool)
    dist = np.linalg.norm(origins[:, None, :]-origins[None, :, :], axis=2)
    for i, v in enumerate(votes):
        close = good & good[i] & (np.abs(votes-v).max(axis=2) <= 8)
        n = close.sum(axis=0)
        baseline = (close & (dist[i, :, None] > .25)).any(axis=0)
        prefer = (n > best) | ((n == best) & baseline & ~support)
        best[prefer] = n[prefer]
        total[prefer] = (votes[:, prefer]*close[:, prefer, None]).sum(axis=0)
        support[prefer] = baseline[prefer]
    expected = np.rint(total/np.maximum(best, 1)[:, None]).astype(np.int16)
    return support & (best*2 > good.sum(axis=0)), expected


def samples(view, y, x):
    z = view.nz[y, x]
    return {key: (color[y, x], np.abs(depth[y, x]-z) <= .0075*z)
            for key, (color, depth) in view.runs.items()}


def record(results, region, selected, start, *, end=None, expected=None):
    """Match on the intersection. Report every lost sample per candidate."""
    if not selected.any():
        return
    visible = {}
    common = selected.copy()
    for tag, (_, valid) in start.items():
        visible[tag] = valid if end is None else (valid & end[tag][1])
        common &= visible[tag]
    for tag, (rgb, _) in start.items():
        b = results[tag][region]
        diff = magnitude(rgb[common], (expected if end is None else end[tag][0])[common])
        b["tested"] += int(selected.sum())
        b["absent"] += int((selected & ~visible[tag]).sum())
        b["common"] += len(diff)
        b["sum"] += int(diff.sum())
        b["at_least_20"] += int((diff >= 20).sum())
        b["at_least_45"] += int((diff >= 45).sum())


def source_visibility(f, y, x):
    """Classify eye hits using the physical depth of the same desktop rays."""
    p = eye_point(x, y, .08/f.nz[y, x], f.e, f.w, f.h)
    uv, z, inside = project(p, f.e, False)
    coords = uv*[f.dw, f.dh]
    a, b = coords.clip([0, 0], [f.dw-1, f.dh-1]).astype(int).T
    src = f.z[b, a]*f.e[5]
    # Leave ambiguous contact and sub-pixel depth differences unclassified.
    same = inside & (abs(z-src) < .025 + .0075*z)
    blocked = inside & (z-src > .18 + .05*z) & (src > .08)
    return same, blocked, ~inside, coords


def residuals(f, y, x):
    # Measure the extra contrast across the segment after lighting. Subtract
    # the signed material difference so a small texture step cancels out.
    material = f.eye[y, x].astype(np.int16)
    return {tag: (rgb-material, seen) for tag, (rgb, seen) in samples(f, y, x).items()}


def edge_probe(f, y, x):
    """At one end of a short segment in the eye, what did the flat camera see?"""
    return (*source_visibility(f, y, x), residuals(f, y, x))


def adjacent_contrast(results, f, rows=64):
    """Find narrow occluders that fit entirely between a wider probe's ends.

    Count each neighbouring pair once, including pairs astride a strip
    boundary. Use the same depth and material for every candidate. Missing
    output is recorded separately, so skipping a draw cannot improve a score.
    """
    if rows < 1:
        raise ValueError("rows must be positive")
    for start in range(0, f.h, rows):
        stop = min(f.h, start+rows+1)
        d = f.nz[start:stop]
        valid = np.isfinite(d) & (d > 1.e-5)
        if f.refr is not None:
            valid &= f.refr[start:stop] <= d*1.003 + 2.e-7
        y, x = np.nonzero(valid)
        if not len(x):
            continue
        same, hidden, _, uv = source_visibility(f, y+start, x)
        state = np.zeros(d.shape, dtype=np.int8)
        state[y[same], x[same]] = 1
        state[y[hidden], x[hidden]] = -1
        where = np.zeros((*d.shape, 2), dtype=np.float32)
        where[y, x] = uv
        for dy, dx in ((0, 1), (1, 0)):
            height = min(rows, len(d)-dy)
            width = f.w-dx
            y, x = np.nonzero(state[:height, :width]*state[dy:dy+height, dx:] < 0)
            a, b = y+dy, x+dx
            continuous = abs(d[y, x]-d[a, b]) < .012*np.minimum(d[y, x], d[a, b])
            continuous &= np.linalg.norm(where[y, x]-where[a, b], axis=1) < max(3, .01*f.dw)
            y, a = y+start, a+start
            continuous &= magnitude(f.eye[y, x], f.eye[a, b]) <= 9
            record(results, "adjacent/silhouette", continuous, residuals(f, y, x), end=residuals(f, a, b))


def edge_contrast(results, f):
    """Scan for a flat-camera outline on an uninterrupted eye surface.

    Require steady native depth and colour along the entire segment. Never
    select on the output of the candidate under test. Like a real moving
    shadow, a screen stamp can change contrast without changing geometry.
    The two control regions show the rate away from the suspect boundary.
    """
    if min(f.w, f.h, f.dw, f.dh) < 10:
        raise ValueError("insufficient resolution for edge comparison")
    span = max(1, round(min(f.w, f.h)/607))
    y, x = np.mgrid[span:f.h-span:span, span:f.w-span:span].reshape(2, -1)
    d = f.nz[y, x]
    material = f.eye[y, x]
    for dy, dx in ((0, 1), (1, 0)):
        stable = (d > 1.e-5) & np.isfinite(d)
        # On a plane, inverse eye depth is linear along a row or column.
        slope = (f.nz[y+span*dy, x+span*dx]-f.nz[y-span*dy, x-span*dx])/(2*span)
        for j in range(-span, span+1):
            row, col = y+j*dy, x+j*dx
            z = f.nz[row, col]
            stable &= (abs(z-d) < .014*d) & (abs(z-d-j*slope) < .001*d)
            stable &= magnitude(f.eye[row, col], material) <= 7
            if f.refr is not None:
                stable &= f.refr[row, col] <= z*1.003 + 2.e-7
        if not stable.any():
            continue
        u, v = x[stable], y[stable]
        a, b, off, p, left = edge_probe(f, v-span*dy, u-span*dx)
        c, e, out, q, right = edge_probe(f, v+span*dy, u+span*dx)
        # Extreme grazing rays may span unrelated desktop features.
        near = np.linalg.norm(p-q, axis=1) < max(3, .01*f.dw)
        for name, where in (("silhouette", (a & e) | (b & c)),
                            ("frustum", (a & out) | (off & c)),
                            ("behind", b & e), ("visible", a & c)):
            record(results, "edge/"+name, near & where, left, end=right)


def full_samples(f, rows=64):
    """Visit every interior ray once with the usual visibility tests."""
    if rows < 1:
        raise ValueError("rows must be positive")
    for a in range(1, f.h-1, rows):
        b = min(f.h-1, a+rows)
        y, x = np.mgrid[a:b, 1:f.w-1].reshape(2, -1)
        yield f.sample_at(y, x)


def across(frames, columns, *, edges=False, full=False):
    if len(frames) < 2:
        raise ValueError("at least two camera positions needed")
    origins = np.array([camera(f.c)[1] for f in frames])
    if np.linalg.norm(origins[:, None]-origins[None, :], axis=2).max() <= .25:
        raise ValueError("camera origins did not move far enough to verify lighting")
    results = defaultdict(lambda: defaultdict(Counter))
    if edges:
        for f in frames:
            edge_contrast(results, f)
            adjacent_contrast(results, f)
    batches = ((i, f, batch) for i, f in enumerate(frames)
               for batch in (full_samples(f) if full else (f.sample(columns),)))
    for i, f, (points, y, x) in batches:
        if not len(x):
            continue
        shown, blocked, outside, _, _, _ = lookup(f, points, True)
        base = samples(f, y, x)
        votes = []
        for j, g in enumerate(frames):
            other = change_camera(points, f.c, g.c)
            visible, hidden, off, color, yy, xx = lookup(g, other, True)
            same = visible.copy()
            for dx, dy in ((0, 2), (0, -2), (2, 0), (-2, 0)):
                same &= magnitude(color, g.before[yy+dy, xx+dx]) <= 17
            match, _, _, opaque, v, u = lookup(g, other, False)
            material = magnitude(opaque, f.eye[y, x]) <= 11
            votes.append(np.where((same & (~match | material))[:, None], color.astype(np.int16), -1))
            if np.linalg.norm(origins[i]-origins[j]) < .15:
                continue
            eligible = match & material
            if not eligible.any():
                continue
            end = samples(g, v, u)
            for name, where in (("outside_both", outside & off),
                                ("enters_view", outside & visible),
                                ("behind_both", blocked & hidden),
                                ("revealed", blocked & visible),
                                ("in_both", shown & visible)):
                record(results, "motion/"+name, eligible & where, base, end=end)
        ok, truth = witnesses(np.stack(votes), origins)
        for name, where in (("visible", shown), ("occluded", blocked), ("outside", outside)):
            record(results, "reference/"+name, ok & where, base, expected=truth)
    for groups in results.values():
        for b in groups.values():
            total = b.pop("sum")
            b["mean_error"] = round(total/b["common"], 4) if b["common"] else None
    if not results:
        raise ValueError("no matching surfaces")
    return results


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", type=Path, required=True, help="StudyWorld output directory")
    ap.add_argument("--report", type=Path, required=True, help="New JSON report")
    ap.add_argument("--tag", action="append", required=True)
    density = ap.add_mutually_exclusive_group()
    density.add_argument("--columns", type=int, default=269)
    density.add_argument("--full", action="store_true",
                         help="Check motion and camera agreement for every eligible eye pixel in bounded strips")
    ap.add_argument("--edges", action="store_true", help="Measure contrast across desktop-only silhouettes at both one pixel and a wider spacing")
    ap.add_argument("--subset", type=Path, help="Select one scene from a larger study")
    a = ap.parse_args()
    if len(set(a.tag)) != len(a.tag) or not 16 <= a.columns <= 512:
        ap.error("invalid tags or sample count")
    cases, lighting = common_cases(a.out, a.tag, a.subset)
    if not lighting:
        ap.error("requires a lighting study")
    if len(cases) > 24:
        ap.error("use --subset to compare up to 24 views at a time")
    frames = [Frame(r, a.out, a.tag, lighting=True) for r in cases]
    report = dict(columns=None if a.full else a.columns, views=len(frames), edges=a.edges,
                  tags=across(frames, a.columns, edges=a.edges, full=a.full))
    with a.report.open("x", encoding="utf-8") as f:
        json.dump(report, f, indent=2)


if __name__ == "__main__":
    main()
