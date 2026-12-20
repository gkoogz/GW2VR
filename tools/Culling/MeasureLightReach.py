"""Project tagged gate, roof and cliff witnesses into the FIRST static shadow capture.

    python -B work/deep/metrics/MeasureLightReach.py work/upstream/run9/eyes

Requires MeasureRegisteredRear.py, NumPy and SciPy. Use only for straight
walks starting at the first caster observer, without game camera turns.
Each point is a distinct projected pixel per eye from the old tagged geometry
at the stopped viewpoint. Reconstruct from the stop and subtract the recorded
travel distance along level rear Z. Check the same points by an independent
registration at key 28, including points outside the initial display FOV.
Only fitted and logged tiles are tested. This bounds light-frustum reach.
It does not establish caster submission, shadow reception, occlusion, or
surface identity. Tile percentages overlap. A large triangle can extend
past a light plane even when some of its vertices are inside the volume.
Reject large discrepancies between direct and travel-based estimates.
"""

import argparse
import json
import re
from pathlib import Path

import numpy as np
import MeasureRegisteredRear as rear


def bounds(lines, source):
    tiles = {}
    for line in lines:
        if not line.startswith(f"Shadow bounds | source {source} | tile "):
            continue
        parts = line.split(" | ")
        tile = int(parts[2].split()[1])
        coords = [part.split() for part in parts[3:6]]
        if any(len(part) != 5 for part in coords) or [part[0] for part in coords] != list("XYZ"):
            raise ValueError(f"Unexpected light basis for tile {tile}")
        matrix = np.array([part[1:] for part in coords], dtype=float)
        if matrix.shape != (3, 4) or not np.isfinite(matrix).all() or np.linalg.matrix_rank(matrix[:, :3]) < 3:
            raise ValueError(f"Invalid light coefficients for tile {tile}")
        if tile in tiles and not np.allclose(tiles[tile], matrix, atol=1e-7, rtol=1e-7):
            raise ValueError(f"Ambiguous light transform for source {source} tile {tile}")
        tiles[tile] = matrix
    if not tiles:
        raise ValueError(f"No logged light bounds for initial source {source}")
    return tiles


def fit(folder, lines, key, ref):
    meta = rear.metadata(lines, key)
    if "baseline before casters" not in (meta["latest_caster_adoption"] or ""):
        raise ValueError("Missing paired caster baseline")
    views, tree, normals = ref
    eyes = {e: rear.capture(folder, key, e, physical=True, tier=False) for e in "LR"}
    meta["stereo"] = rear.check_capture_eyes(eyes, physical=True)
    a, t, residual = rear.register(eyes["L"][1], tree, normals, meta["yaw_deg"])
    holdout = rear.summary(rear.score(views["R"], eyes["R"], "R", a, t)["gate control"])
    if holdout["samples"] < 10000 or holdout["pct"]["after_match"] < 95:
        raise ValueError(f"Could not validate key {key} using the independent right gate")
    meta.update(fit_m=round(residual, 4), right_gate_pct=holdout["pct"]["after_match"])
    return (a, t, meta), eyes


def at_start(points, eye, registration):
    a, t, meta = registration
    # The rigid fit maps level NEW LEFT to OLD LEFT. Map old eye to
    # old left, undo the fit, change from new left to head centre, then
    # rotate the current level headset direction into the level rear basis.
    old_left = points + [.064 if eye == "R" else 0., 0., 0.]
    head = (old_left - t) @ rear.yaw(a) - [.032, 0., 0.]
    level = head @ rear.yaw(np.deg2rad(180. - meta["yaw_deg"])).T
    level[:, 2] -= meta["travel_m"]
    return level


def tile_distance(points, matrix):
    # Positive outside. This is the largest distance beyond any violating
    # plane, a lower bound on the distance to the volume near corners.
    basis = matrix[:, :3]
    clip = points @ basis.T + matrix[:, 3]
    norms = np.linalg.norm(basis, axis=1)
    d = np.maximum(([-1., -1., 0.] - clip) / norms, (clip - 1.) / norms)
    return d.max(axis=1), clip


def pct(mask):
    return round(float(mask.mean() * 100), 3) if mask.size else None


def describe(rows, tiles, guard):
    stop, direct, absent = rows[:, :3], rows[:, 3:6], rows[:, 6].astype(bool)
    nearest = np.full(len(stop), np.inf)
    initial = nearest.copy()
    details = {}
    for tile, matrix in tiles.items():
        distance, clip = tile_distance(stop, matrix)
        corroboration, _ = tile_distance(direct, matrix)
        nearest = np.minimum(nearest, distance)
        initial = np.minimum(initial, corroboration)
        details[tile] = dict(inside_pct=pct(distance <= 0), direct_inside_pct=pct(corroboration <= 0),
                             clip_min_max=[clip.min(axis=0).round(4).tolist(), clip.max(axis=0).round(4).tolist()],
                             outside_pct_by_plane={k: pct(mask) for k, mask in zip(
                                 ("X-", "X+", "Y-", "Y+", "Z-", "Z+"),
                                 (clip[:, 0] < -1, clip[:, 0] > 1, clip[:, 1] < -1, clip[:, 1] > 1,
                                  clip[:, 2] < 0, clip[:, 2] > 1))})
    discrepancy = np.linalg.norm(stop - direct, axis=1)
    # A point close to a boundary is inconclusive even when both fits
    # happen to agree on its side of the boundary.
    margin = np.maximum(guard, discrepancy)
    inside = (nearest < -margin) & (initial < -margin)
    outside = (nearest > margin) & (initial > margin)
    return dict(samples=len(rows), missing=int(absent.sum()), inside_pct=pct(nearest <= 0),
                direct_inside_pct=pct(initial <= 0), missing_inside_pct=pct(nearest[absent] <= 0),
                inside_both_with_guard_pct=pct(inside), outside_both_with_guard_pct=pct(outside),
                uncertain_pct=pct(~(inside | outside)),
                signed_plane_distance_m_min_p50_max=np.percentile(nearest, [0, 50, 100]).round(3).tolist(),
                cross_check_difference_m_p50_p95_max=np.percentile(discrepancy, [50, 95, 100]).round(3).tolist(),
                tiles=details)


def measure(folder, root, key, guard, max_drift=1.):
    lines = (folder.parent / "trace.txt").read_text().splitlines()
    ref = rear.reference(root, key)
    first, _ = fit(folder, lines, 28, ref)
    stop, eyes = fit(folder, lines, 126, ref)
    if abs(first[2]["travel_m"]) > .1:
        raise ValueError("Initial anchor moved before the stereo control")
    first_sample = next(i for i, line in enumerate(lines) if line.startswith("Walk sample 28 | "))
    match = next((m for line in lines[:first_sample] if (m := re.match(r"Caster layer \| sequence (\d+) \| adopted 1 ", line))), None)
    if not match or int(match[1]) > first[2]["primary_sequence"]:
        raise ValueError("A stationary initial caster capture could not be verified")
    source = int(match[1])
    tiles = bounds(lines, source)
    rows = {}
    for eye in "LR":
        tag, points = ref[0][eye]
        src, dst, expected = rear.project(points, eye, *stop[:2])
        masks = rear.regions(src, tag)
        _, _, farther, clear = rear.classify(eyes[eye][1], dst, expected)
        for name, mask in masks.items():
            if not mask.any():
                continue
            p = points.reshape(-1, 3)[src[mask]]
            rows.setdefault(name, []).append(np.column_stack((
                at_start(p, eye, stop), at_start(p, eye, first), (farther | clear)[mask])))
    if not rows:
        raise ValueError("No visible registered witnesses")
    regions = {name: describe(np.concatenate(group), tiles, guard) for name, group in rows.items()}
    worst = max(r["cross_check_difference_m_p50_p95_max"][1] for r in regions.values())
    if worst > max_drift:
        raise ValueError(f"Initial and travel-based estimates disagree by {worst:.3f} m at p95. "
                         "Check the camera heading, motion path and observer height.")
    return dict(source=source, fitted_tiles=sorted(tiles), reference=key, guard_m=guard, max_drift_m=max_drift,
                first=first[2], stopped=stop[2], regions=regions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--reference", type=Path, default=rear.REFERENCE)
    parser.add_argument("--reference-key", type=int, choices=(62, 79, 93), default=79)
    parser.add_argument("--guard", type=float, default=.5, help="conservative plane margin in metres")
    parser.add_argument("--max-drift", type=float, default=1., help="maximum allowed p95 discrepancy in metres")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    if not 0 <= args.guard < 100:
        parser.error("Guard must be in [0,100) metres")
    if not 0 < args.max_drift < 100:
        parser.error("Maximum drift must be in (0,100) metres")
    folder = args.run if args.run.name == "eyes" else args.run / "eyes"
    report = measure(folder, args.reference, args.reference_key, args.guard, args.max_drift)
    if args.json:
        print(json.dumps(report, indent=2))
        return
    print(f"Source {report['source']}, fitted tiles {report['fitted_tiles']}, stopped travel {report['stopped']['travel_m']} m, "
          f"minimum guard {args.guard} m, right gate matches "
          f"{report['first']['right_gate_pct']}% / {report['stopped']['right_gate_pct']}%")
    print("Region           samples   in%  check%   safely-in%  safely-out%  signed plane m [min,median,max]  discrepancy m [p50,p95,max]")
    for name, r in report["regions"].items():
        print(f"{name:15} {r['samples']:7} {r['inside_pct']:6.2f} {r['direct_inside_pct']:7.2f}"
              f" {r['inside_both_with_guard_pct']:11.2f} {r['outside_both_with_guard_pct']:12.2f}"
              f"  {str(r['signed_plane_distance_m_min_p50_max']):32} {r['cross_check_difference_m_p50_p95_max']}")
    for tile, detail in report["regions"].get("cliff", {}).get("tiles", {}).items():
        print(f"Cliff tile {tile} inside {detail['inside_pct']}%, clip min/max {detail['clip_min_max']}, "
              f"outside % {detail['outside_pct_by_plane']}")
    print("Positive distances are outside. Coverage in fitted light bounds does not prove a submitted caster.")


if __name__ == "__main__":
    main()
