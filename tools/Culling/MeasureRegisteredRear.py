"""Check Lion's Arch FASTWALK depth against the older four-way, tagged view.

From workspace root, using NumPy and SciPy:
    python work/deep/metrics/MeasureRegisteredRear.py work/upstream/run6/eyes
    python work/deep/metrics/MeasureRegisteredRear.py work/upstream/run7/eyes --keys 126 60 --json
    python work/deep/metrics/MeasureRegisteredRear.py work/upstream/run7 --keys 28 106 126 --physical --tier
    python work/deep/metrics/MeasureRegisteredRear.py work/upstream/run7 --keys 126 --physical --sensitivity
    python work/deep/metrics/MeasureRegisteredRear.py work/upstream/run6 --keys 105 106 107 125 126 127 59 60 61

Requires a matching trace.txt beside each eyes directory. Default reference
is work/visibility/build/eyes/tags79-{L,R}.bin. Choose --reference-key 62
for the original orbit or 93 for the refreshed front with retained sides.
Their projected support differs. This is specific to that
reference and the symmetric 1120 x 1000, 64 mm IPD simulator. The newer
avatar-locked poses must use -9 degrees pitch and the same projection.

Fit only a yaw and translation from a subsample of the LEFT gate. Score the
RIGHT gate independently before accepting the registration. Reproject the
reference's visible surface points, keeping the nearest old point per target
pixel. Allow one pixel of registration/raster uncertainty in the new frame.
There is no interpolation and no assumption that two views share an origin.
Coverage is conditional on reference support, not a share of the world.
Depth agreement cannot prove material, object identity or freshness.
The gate holdout sees the same surface through the other eye. It does not
provide an independent world reference. A separate inverse-depth disparity
check rejects duplicated, reversed and incompatible stereo pairs.
Roof percentages weight projected pixels from selected mesh IDs. A closer
surface may occlude them. --sensitivity reports a central-pixel check at
the usual tolerance plus a tighter check at max(0.25 m, 0.5%). These are
alternative tolerances, not statistical confidence bounds.
By default score written depth. --physical removes the 1.2% projection
bias in CasterLayer.h for pixels won by the caster pass. --tier scores
the intermediate caster pass in the same final pose registration.
"""

import argparse
import json
import re
import sys
from pathlib import Path

import numpy as np
from scipy.spatial import cKDTree

W, H = 1120, 1000
FX, FY = 560 / np.tan(.7328151), 500 / np.tan(.6769149)
SIN, COS = np.sin(np.deg2rad(9)), np.cos(np.deg2rad(9))
# X right, Y up, Z forward. Row vectors from a pitched eye to level: @ PITCH.T
PITCH = np.array([[1., 0., 0.], [0., COS, -SIN], [0., SIN, COS]])
REFERENCE = Path(__file__).resolve().parents[2] / "visibility"
KEYS = (28, 106, 126, 60)
FLANK_KEYS = (105, 107, 125, 127, 59, 61)
# These mesh IDs are local to the tagged reference, never applied to a new run.
FAMILIES = {429: 1440, 1829: 5184, 233: 28446, 1828: 33375, 1598: 1302,
            1581: 16734, 1788: 20430, 223: 4536, 1613: 2394, 1578: 25170, 1596: 2055}


def read(path, tagged=False):
    if path.stat().st_size != 8 * W * H:
        raise ValueError(f"Wrong stereo capture dimensions in {path}")
    a, b = np.fromfile(path, "<f4").reshape(2, H, W)
    for z in (b,) if tagged else (a, b):
        if not np.isfinite(z).all() or z.min() < 0 or z.max() > 1:
            raise ValueError(f"Invalid reversed depth in {path}")
    if tagged:
        return a.view("<u4") & 65535, b
    if (b < a).any():
        raise ValueError(f"Second depth plane receded in {path}. Check capture format.")
    return a, b


def capture(folder, key, eye, physical, tier):
    a, b = read(folder / f"depth{key}-{eye}.bin")
    samples = [a, b]
    if tier:
        path = folder / f"tier{key}-{eye}.bin"
        if path.stat().st_size != 4 * W * H:
            raise ValueError(f"Wrong tier size in {path}")
        t = np.fromfile(path, "<f4").reshape(H, W)
        if not np.isfinite(t).all() or (t < a).any() or (t > b).any():
            raise ValueError(f"Intermediate depth outside paired bounds in {path}")
        samples.append(t)
    if physical:
        # ProbeEyes draws only additive casters between the two snapshots.
        # A winning caster stored .08 * .988 / z instead of .08 / z.
        for z in samples[1:]:
            np.divide(z, .988, out=z, where=z > a)
    return samples


def axial(raw):
    return np.divide(.08, raw, out=np.full(raw.shape, np.inf), where=raw > 0)


def stereo_check(left, right):
    """Infer effective baseline from sloped, locally planar patches.

    For rectified eyes the same point moves left by fx * B / Z pixels.
    On one planar triangle inverse depth varies linearly across a row.
    Use the nominal disparity to pick a candidate right segment, then
    solve its line equation without clamping the inferred disparity.
    This verifies sign and scale, not optical calibration of a real HMD.
    """
    if left.shape != right.shape or left.shape != (H, W):
        raise ValueError("Expected two full-size depth planes")
    y, x = np.mgrid[3:H-3:8, 50:W-50:8]
    a = left[y, x].astype(float)
    valid = (a > .08 / 200) & (a < .08 / 1.2)
    y, x, a = y[valid], x[valid], a[valid]
    j = np.floor(x - FX * .064 * a / .08).astype(int)
    b = right[y, j].astype(float)
    slope = right[y, j+1] - b
    left_slope = (left[y, x+1] - left[y, x-1]) / 2.
    use = ((np.abs(slope) > .0002 * a) & (np.abs(slope) < .025 * a) &
           (np.abs(slope - left_slope) < .15 * np.abs(slope)))
    if use.sum() < 128:
        raise ValueError("Too few sloped stereo samples to validate eye order")
    disparity = x[use] - j[use] - (a[use] - b[use]) / slope[use]
    mm = 80. * disparity / (FX * a[use])
    quartiles = np.percentile(mm, [25, 50, 75])
    if not np.isfinite(quartiles).all() or np.max(np.abs(quartiles - 64.)) > 2.:
        raise ValueError(f"Unexpected stereo baseline quartiles in mm: {quartiles.round(3)}")
    return {"samples": len(mm), "baseline_mm_p25_p50_p75": quartiles.round(3).tolist()}


def check_capture_eyes(eyes, physical):
    # Remove the known caster bias for the optical check even when the
    # caller wishes to study the depth values as originally written.
    def corrected(pair):
        a, b = pair[:2]
        return b if physical else np.where(b > a, b / .988, b)
    return stereo_check(corrected(eyes["L"]), corrected(eyes["R"]))


def cloud(raw):
    y, x = np.indices((H, W), dtype="f4")
    z = np.where(raw > 0, axial(raw), 0.)
    return np.stack(((x + .5 - W / 2) * z / FX, (H / 2 - y - .5) * z / FY, z), axis=-1)


def yaw(a):
    c, s = np.cos(a), np.sin(a)
    return np.array([[c, 0., s], [0., 1., 0.], [-s, 0., c]])


def reference(root, key=79):
    trace = (root / "trace.txt").read_text()
    ids = {int(i): int(n) for i, n in re.findall(r"Trace mesh (\d+) \| .*?indices (\d+)", trace)}
    if any(ids.get(i) != n for i, n in FAMILIES.items()):
        raise ValueError("Reference mesh IDs do not match the four-direction trace")
    views, raw = {}, {}
    for eye in "LR":
        tag, depth = read(root / "build" / "eyes" / f"tags{key}-{eye}.bin", tagged=True)
        raw[eye] = depth
        views[eye] = tag, cloud(depth)
    stereo_check(raw["L"], raw["R"])
    tag, p = views["L"]
    # Reject depth discontinuities and nearly edge-on regions in the gate.
    use = np.isin(tag, [233, 1828]) & (p[:, :, 2] > 55) & (p[:, :, 2] < 95)
    dy, dx = np.gradient(p, axis=(0, 1))
    use &= np.maximum(np.linalg.norm(dx, axis=-1), np.linalg.norm(dy, axis=-1)) < .7
    normal = np.cross(dx[use], dy[use])
    normal /= np.maximum(np.linalg.norm(normal, axis=-1, keepdims=True), 1e-7)
    return views, cKDTree(p[use]), normal


def register(depth, tree, normals, heading=180.):
    # Robust point-to-plane ICP with a level horizon. The gate is a static,
    # high-relief control visible in both runs. Do not fit roofs or cliff.
    if abs(heading - 180.) <= 3.:
        turn = 0.
        samples = cloud(depth)[70:350:6, 397:682:6].reshape(-1, 3) @ PITCH.T
    else:
        # The head yaw supplies an initial direction only. Independently fit
        # every eye pair. The player may move between neighbouring headings.
        turn = np.deg2rad(180. - heading)
        samples = cloud(depth)[::6, ::6].reshape(-1, 3) @ PITCH.T @ yaw(turn).T
        u = samples @ PITCH
        x = W / 2 + FX * u[:, 0] / np.maximum(u[:, 2], .01)
        y = H / 2 - FY * u[:, 1] / np.maximum(u[:, 2], .01)
        samples = samples[(x >= 397) & (x < 682) & (y >= 70) & (y < 350)]
    samples = samples[(samples[:, 2] > 60) & (samples[:, 2] < 140)]
    if len(samples) < 700:
        raise ValueError("Insufficient left gate support")
    angle = 0.
    shift = np.array([0., -4., 82. - np.median(samples[:, 2])])
    for step in range(60):
        rotated = samples @ yaw(angle).T
        current = rotated + shift
        dist, index = tree.query(current)
        n = normals[index]
        residual = np.sum((current - tree.data[index]) * n, axis=1)
        jacobian = np.column_stack((rotated[:, 2]*n[:, 0] - rotated[:, 0]*n[:, 2], n))
        w = 1 / (1 + (dist / max(.28, 2.4 - .08 * step)) ** 2)
        delta, _, rank, singular = np.linalg.lstsq(w[:, None]*jacobian, -w*residual, rcond=None)
        if rank != 4 or singular[-1] < 1e-6 * singular[0] or not np.isfinite(delta).all():
            raise ValueError("Gate depth does not constrain all four fit parameters")
        angle += delta[0]
        shift += delta[1:]
        if np.linalg.norm(delta) < 1e-5:
            break
    dist = tree.query(samples @ yaw(angle).T + shift)[0]
    median = float(np.median(dist))
    if median > .20 or abs(angle) > np.deg2rad(12):
        raise ValueError(f"Gate fit rejected (median {median:.3f} m, yaw {np.rad2deg(angle):.3f} deg)")
    return angle + turn, shift, median


def project(p, eye, angle, shift):
    p = p.reshape(-1, 3)
    index = np.flatnonzero((p[:, 2] > 0) & (p[:, 2] < 250))
    # Fit is left optical centre to left optical centre. Correct the right
    # centres on both ends in each eye pair's own horizontal basis.
    offset = np.array([.064 if eye == "R" else 0., 0., 0.])
    q = ((p[index] + offset - shift) @ yaw(angle) - offset) @ PITCH
    z = q[:, 2]
    u = np.floor(W / 2 + FX * q[:, 0] / np.maximum(z, .01))
    v = np.floor(H / 2 - FY * q[:, 1] / np.maximum(z, .01))
    keep = (u >= 1) & (u < W-1) & (v >= 1) & (v < H-1) & (z > .1) & (z < 250)
    dst = (v[keep] * W + u[keep]).astype(np.int64)
    index, z = index[keep], z[keep]
    zbuffer = np.full(W*H, np.inf)
    np.minimum.at(zbuffer, dst, z)
    front = np.flatnonzero(z == zbuffer[dst])
    unique, first = np.unique(dst[front], return_index=True)
    return index[front[first]], unique, zbuffer[unique]


def regions(index, tag):
    x, y = index % W, index // W
    tags = tag.ravel()[index]
    return {
        "gate control": np.isin(tags, [233, 1828]) & (x >= 390) & (x < 720) & (y >= 130) & (y < 390),
        "cliff": np.isin(tags, [429, 1829]) & (x >= 380) & (x < 780) & (y < 130),
        "left roofs": np.isin(tags, [1598, 1581, 1788, 223]) & (x < 320) & (y < 360),
        "right roofs": np.isin(tags, [1613, 1578, 1596]) & (x >= 800) & (y < 360),
        "left flank": (x >= 180) & (x < 380) & (y >= 240) & (y < 370),
        "right flank": (x >= 740) & (x < 940) & (y >= 240) & (y < 370),
    }


def classify(raw, dst, expected):
    # A near foreground object may legitimately hide a reference point.
    # A clear or too-far neighbourhood provides evidence of missing depth.
    z = axial(raw).ravel()
    tol = np.maximum(.80, .02 * expected)
    seen = np.zeros(dst.size, bool)
    closer = np.zeros(dst.size, bool)
    match = np.zeros(dst.size, bool)
    for row in (-W, 0, W):
        for col in (-1, 0, 1):
            value = z[dst + row + col]
            seen |= np.isfinite(value)
            closer |= value < expected - tol
            match |= np.abs(value - expected) <= tol
    return match, closer & ~match, seen & ~closer & ~match, ~seen


def score(view, pair, eye, angle, shift, by_family=False, *, with_indices=False):
    tag, p = view
    src, dst, expected = project(p, eye, angle, shift)
    masks = regions(src, tag)
    # A projected patch cannot count as both missing and occluded. Limit
    # evaluation to the selected regions before allocating patch arrays.
    use = np.logical_or.reduce(list(masks.values()))
    masks = {name: m[use] for name, m in masks.items()}
    dst, expected = dst[use], expected[use]
    if by_family:
        tags = tag.ravel()[src[use]]
        for name in ("cliff", "left roofs", "right roofs", "gate control"):
            for family in np.unique(tags[masks[name]]):
                masks[f"{name} #{family} ({FAMILIES[family]})"] = masks[name] & (tags == family)
    before = classify(pair[0], dst, expected)[0]
    match, nearer, farther, clear = classify(pair[1], dst, expected)
    error = np.abs(axial(pair[1].ravel()[dst]) - expected)
    center = error <= np.maximum(.8, .02 * expected)
    tight = error <= np.maximum(.25, .005 * expected)
    columns = [before, match, nearer, farther, clear, expected, dst % W, dst // W, center, tight]
    if len(pair) == 3:
        first = classify(pair[2], dst, expected)[0]
        columns.extend([first, match & ~first, first & ~match])
    rows = np.column_stack(columns)
    scores = {name: rows[m] for name, m in masks.items()}
    if with_indices:
        source = src[use]
        return scores, {name: source[m] for name, m in masks.items()}
    return scores


def summary(rows):
    n = len(rows)
    if n == 0:
        return {"samples": 0}
    keys = ("before_match", "after_match", "nearer", "farther", "clear")
    counts = dict(zip(keys, map(int, rows[:, :5].sum(axis=0))))
    if sum(counts[k] for k in keys[1:]) != n:
        raise ValueError("Invalid classification")
    counts["missing"] = counts["farther"] + counts["clear"]
    counts["center_match"], counts["tight_center"] = map(int, rows[:, 8:10].sum(axis=0))
    if rows.shape[1] > 10:
        counts.update(zip(("tier1_match", "tier2_gained", "tier2_lost"), map(int, rows[:, 10:].sum(axis=0))))
    return dict(samples=n, counts=counts, pct={k: round(100*v/n, 3) for k, v in counts.items()},
                expected_axial_m_p01_p99=np.percentile(rows[:, 5], [1, 99]).round(2).tolist(),
                xy_p02_p98=np.percentile(rows[:, 6:], [2, 98], axis=0).astype(int).tolist())


def metadata(lines, key):
    layer = None
    samples = []
    for line in lines:
        if line.startswith("Caster layer | sequence ") and " | adopted 1 " in line:
            layer = line
        if line.startswith(f"Walk sample {key} | "):
            fields = dict(part.rsplit(" ", 1) for part in line.split(" | ")[1:])
            samples.append((fields, layer))
    marker = f"Walk files {key} | complete"
    if len(samples) != 1 or not any(line == marker or line.startswith(marker + " | ") for line in lines):
        raise ValueError(f"Expected one complete capture for key {key}")
    fields, layer = samples[0]
    limit = 35 if key in FLANK_KEYS else 3
    yaw_deg, travel, age = map(float, (fields["yaw"], fields["travel m"], fields["primary age ms"]))
    if not np.isfinite([yaw_deg, travel, age]).all() or travel < 0 or age < 0:
        raise ValueError(f"Invalid camera telemetry for key {key}")
    if fields["anchored"] != "1" or abs(yaw_deg-180) > limit:
        raise ValueError(f"Key {key} is not an anchored rear pose")
    return dict(yaw_deg=yaw_deg, travel_m=travel,
                primary_sequence=int(fields["sequence"]), primary_age_ms=age,
                latest_caster_adoption=layer)


def audit(folder, key, ref, lines, by_family=False, physical=False, tier=False):
    meta = metadata(lines, key)
    views, tree, normals = ref
    if physical and "baseline before casters" not in (meta["latest_caster_adoption"] or ""):
        raise ValueError("Cannot identify the paired additive caster depth for bias correction")
    eyes = {e: capture(folder, key, e, physical, tier) for e in "LR"}
    meta["stereo"] = check_capture_eyes(eyes, physical)
    angle, shift, median = register(eyes["L"][1], tree, normals, meta["yaw_deg"])
    raw = {e: score(views[e], eyes[e], e, angle, shift, by_family) for e in "LR"}
    raw["LR"] = {name: np.concatenate([raw[e][name] for e in "LR" if name in raw[e]])
                 for name in dict.fromkeys([*raw["L"], *raw["R"]])}
    results = {e: {k: summary(v) for k, v in rows.items()} for e, rows in raw.items()}
    check = results["R"]["gate control"]
    if check["samples"] < 10000 or check["pct"]["after_match"] < 95.:
        raise ValueError(f"Key {key} rejected by held-out right gate, {check}")
    return dict(**meta, caster_bias_removed=physical, tier_comparison=tier, yaw_fit_deg=round(float(np.rad2deg(angle)), 3),
                median_gate_residual_m=round(median, 4), eyes=results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eyes", type=Path, nargs="+")
    parser.add_argument("--reference", type=Path, default=REFERENCE)
    parser.add_argument("--reference-key", type=int, choices=(62, 79, 93), default=79)
    parser.add_argument("--keys", type=int, nargs="+", choices=KEYS + FLANK_KEYS, default=KEYS)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--by-family", action="store_true", help="split tagged regions by old mesh ID (index count)")
    parser.add_argument("--physical", action="store_true", help="undo CasterLayer's 1.2%% depth bias")
    parser.add_argument("--tier", action="store_true", help="compare the optional tier*.bin depth after the first pass")
    parser.add_argument("--sensitivity", action="store_true", help="also report center-only and tighter depth checks")
    args = parser.parse_args()
    ref = reference(args.reference, args.reference_key)
    reports = {}
    rejected = False
    for root in args.eyes:
        folder = root if root.name == "eyes" else root / "eyes"
        run = reports[str(folder)] = {}
        try:
            lines = (folder.parent / "trace.txt").read_text().splitlines()
        except OSError as error:
            run["rejected"] = str(error)
            print(f"{folder} rejected: {error}", file=sys.stderr)
            rejected = True
            continue
        for key in args.keys:
            try:
                out = run[key] = audit(folder, key, ref, lines, args.by_family, args.physical, args.tier)
                out["reference_key"] = args.reference_key
            except (ValueError, OSError, KeyError) as error:
                run[key] = {"rejected": str(error)}
                print(f"{folder} key {key} rejected: {error}", file=sys.stderr)
                rejected = True
                continue
            if args.json:
                continue
            check = out["eyes"]["R"]["gate control"]["pct"]["after_match"]
            print(f"\n{folder} key {key} reference {args.reference_key} yaw {out['yaw_deg']:.1f}deg travel {out['travel_m']:.2f}m "
                  f"primary {out['primary_sequence']} age {out['primary_age_ms']:.0f}ms "
                  f"fit {out['median_gate_residual_m']:.3f}m right gate {check:.2f}%")
            width = 28 if args.by_family else 15
            tier_label = "   tier1%    gain%    loss%" if args.tier else ""
            extra_label = "  center%   tight%" if args.sensitivity else ""
            print(f"{'region':{width}} samples   before%   match%  nearer% farther%   clear% missing%{tier_label}{extra_label}  expected m (1-99%)")
            for name, result in out["eyes"]["LR"].items():
                if not result["samples"]:
                    print(f"{name:{width}} no reference support in view")
                    continue
                pct = result["pct"]
                tier_data = (f" {pct['tier1_match']:8.2f} {pct['tier2_gained']:8.2f} {pct['tier2_lost']:8.2f}"
                             if args.tier else "")
                extra_data = (f" {pct['center_match']:8.2f} {pct['tight_center']:8.2f}" if args.sensitivity else "")
                print(f"{name:{width}} {result['samples']:7} {pct['before_match']:9.2f} {pct['after_match']:8.2f}"
                      f" {pct['nearer']:8.2f} {pct['farther']:8.2f} {pct['clear']:8.2f} {pct['missing']:8.2f}"
                      f"{tier_data}{extra_data}  {result['expected_axial_m_p01_p99']}")
    if args.json:
        print(json.dumps(reports, indent=2))
    else:
        print("\nPooled stereo, 3x3 search, tolerance max(0.80 m, 2%). Missing = farther + clear."
              "\nNearer can be occlusion. Reference support varies by pose. Labels denote old mesh regions.")
        print("Caster bias removed." if args.physical else "Using written depth including caster bias.")
        if args.sensitivity:
            print("Center = same tolerance, no neighbour search. Tight = central pixel within max(0.25 m, 0.5%).")
    if rejected:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
