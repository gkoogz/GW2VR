"""Check stereo visibility against actual desktop geometry in a motion audit.

A source point visible in one frame can disappear before it gets to the eyes.
Test its depth and distinguish occlusion, disagreement and a missing fragment.
For the wider eye FOV, independently reproject surfaces observed at two other
poses. These are leads for investigation, not evidence about unseen objects.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import json
import numpy as np

from CompareWorld import change_camera, classifier, count, flat, grid, image, project, row, unproject


def bounds(a):
    a = np.asarray(a)
    if not a.size or not np.isfinite(a).all():
        raise ValueError("Expected finite observations")
    return dict(zip(("min", "p05", "mean", "p95", "max"),
                    (round(float(v), 6) for v in [a.min(), np.percentile(a, 5),
                                                   a.mean(), np.percentile(a, 95), a.max()])))


def pair_metrics(path):
    p = np.loadtxt(path/"pairs.tsv", ndmin=2, skiprows=1)
    q = np.loadtxt(path/"overlap.tsv", ndmin=2, skiprows=1)
    if (len(p) < 2 or p.shape[1] != 22 or q.shape != (len(p), 6)
            or not np.array_equal(p[:, :3], q[:, :3])
            or (np.diff(p[:, 0]) < 0).any() or not np.isfinite(p).all()
            or not np.isfinite(q).all()):
        raise ValueError("Unmatched or incomplete clocks")
    f = np.column_stack([p[:, 20:22], q[:, 4]])
    if (f < 0).any() or (f > 1).any():
        raise ValueError("Missing coverage")
    result = dict(pairs=len(p), elapsed_ms=float(p[-1, 0]), angle_deg=bounds(np.degrees(q[:, 3])),
                  central_40deg_20m=bounds(q[:, 4]), both_5m=bounds(p[:, 20]),
                  both_100m=bounds(p[:, 21]), age_ms=bounds(p[:, 18]),
                  yaw_range_deg=float(np.ptp(np.degrees(np.unwrap(p[:, 3])))),
                  pitch_range_deg=float(np.ptp(np.degrees(p[:, 4]))),
                  desk_range_deg=float(np.ptp(np.degrees(np.unwrap(p[:, 5])))))
    if (path/"origin.tsv").exists():
        # The camera and avatar are recorded at the same sample.
        o = np.loadtxt(path/"origin.tsv", ndmin=2)
        if len(o) and o.shape[1] == 10:
            result["sample_back_m"] = bounds(np.linalg.norm(o[:, [5, 7]], axis=1))
            result["sample_height_m"] = bounds(o[:, 6])
    return result

def source_grid(depth, eye, columns):
    """Avoid edge ambiguity by requesting a stable 5 pixel cross."""
    h, w = depth.shape
    y, x = grid(h, w, columns)
    z = depth[y, x].astype(np.float64)
    valid = (z > .08/eye[5]) & (z < .998)
    for j, i in ((0, 2), (0, -2), (-2, 0), (2, 0)):
        sample = depth[y+j, x+i]
        valid &= ((sample > 0) & (sample < .998) &
                  (np.abs(z-sample) <= np.maximum(.04/eye[5], .012*z)))
    return unproject(x[valid], y[valid], z[valid]*eye[5], eye)


def compare(points, eye, depth):
    uv, z, inside = project(points, eye)
    uv = uv[inside]
    if not len(uv):
        return {"tested": 0, "matched": 0, "nearer": 0, "missing": 0, "open": 0}
    same, nearer, _, y, x = classifier(uv, z[inside], depth)
    missing = ~(same | nearer)
    return dict(tested=len(uv), matched=count(same), nearer=count(nearer),
                missing=count(missing), open=count(missing & (depth[y, x] == 0)))

def outside_grid(n, frames, points, direction):
    """Use two adjacent desktop poses as independent geometry witnesses.

    Only test points that project outside pose n's lens. Keep past and
    future evidence separate. A newly revealed surface is a different
    problem from losing already-seen scenery.
    """
    k, m = n+direction, n+2*direction
    if k not in frames or m not in frames:
        return np.empty((0, 3))
    e, c, _ = frames[n]
    _, other, _ = frames[k]
    em, cm, ref = frames[m]
    p = change_camera(points[k], other, c)
    _, _, seen = project(p, e, False)
    p = p[~seen]
    if not len(p):
        return p
    uv, z, ok = project(change_camera(p, c, cm), em, False)
    if not ok.any():
        return p[:0]
    _, _, interior, _, _ = classifier(uv[ok], z[ok], ref, em[5])
    return p[ok][interior]


def summary(rows, name):
    group = [r[name] for r in rows]
    totals = {k: sum(s[k] for s in group) for k in group[0]}
    # Exclude samples where a closer surface legitimately occludes the point.
    valid = totals["tested"]-totals["nearer"]
    totals["gap_pct"] = round(100*totals["missing"]/valid, 4) if valid else None
    totals["open_pct"] = round(100*totals["open"]/valid, 4) if valid else None
    return totals


def study(path, columns=240):
    if not 16 <= columns <= 1024:
        raise ValueError("Expected 16 through 1024 sample columns")
    metrics = pair_metrics(path)
    if not (path/"complete").is_file():
        raise ValueError("Incomplete stereo take")
    frames, points = {}, {}
    for n in range(12):
        e = row(path/"eyes.tsv", n, 0)
        c = row(path/"camera.tsv", n)
        if (len(e) < 31 or len(c) < 11 or e[3] < 5 or e[4] < 5 or e[5] <= .08 or
                min(e[6:8]) <= 0 or e[17] >= e[18] or e[19] >= e[20]):
            raise ValueError("Invalid depth or lens metadata")
        depth = flat(path/f"{n:02d}-0-depth.f32", (int(e[4]), int(e[3])))
        frames[n] = e, c, depth
        points[n] = source_grid(depth, e, columns)
    results = []
    for n in range(1, 12):
        left = frames[n][0]
        previous = outside_grid(n, frames, points, -1)
        future = outside_grid(n, frames, points, 1)
        for i in range(2):
            e = row(path/"eyes.tsv", n, i)
            if (not np.array_equal(left[2:8], e[2:8]) or
                    abs(np.linalg.norm(e[10:14])-1) > .001 or
                    not np.allclose(left[10:14], e[10:14], atol=1e-4)):
                raise ValueError(f"Unmatched stereo metadata at pose {n}")
            base = f"{n:02d}-{i}"
            rgb = image(path/f"{base}-final.ppm")
            depth = flat(path/f"{base}-visible-depth.f32", rgb.shape)
            if not np.isfinite(depth).all() or depth.min() < 0 or depth.max() > 1:
                raise ValueError(f"Invalid eye depth at {base}")
            blank = (depth == 0) & (rgb[:, :, 0] == 0) & (rgb[:, :, 1] == 0) & (rgb[:, :, 2] == 0)
            results.append(dict(pose=n, eye=i, sequence=int(e[2]), sky_enabled=bool(e[30]),
                                empty_black=count(blank), pixels=int(depth.size),
                                current=compare(points[n], e, depth), prior=compare(previous, e, depth),
                                future=compare(future, e, depth)))
    return dict(metrics=metrics, current=summary(results, "current"),
                prior=summary(results, "prior"), future=summary(results, "future"),
                details=results, columns=columns)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="visibility take directory")
    parser.add_argument("--out", type=Path, help="save the complete report")
    parser.add_argument("--columns", type=int, default=240)
    parser.add_argument("--pairs-only", action="store_true", help="also supports older motion takes")
    args = parser.parse_args()
    report = (dict(metrics=pair_metrics(args.path)) if args.pairs_only
              else study(args.path, args.columns))
    if args.out:
        args.out.write_text(json.dumps(report, indent=2, allow_nan=False)+"\n", encoding="utf-8")
    print(json.dumps({k: v for k, v in report.items() if k != "details"}, indent=2, allow_nan=False))
