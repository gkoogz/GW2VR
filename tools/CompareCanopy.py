"""Measure which native eye surfaces are hidden from the desktop camera.

The frame simulator can also render an omission control in the same pose.
Compare its left-eye depth with the ordinary native pass before lighting,
desktop recovery, transparency and display grading. The right eye verifies
submission counts only. A depth change alone does not establish correctness.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path

import numpy as np

from CompareMotion import eye_point
from CompareWorld import flat, image, project, row


def desktop_support(uv, z, source, scale):
    # Do not turn subpixel rounding at a leaf or silhouette boundary
    # into proof of a disocclusion. Require all four neighbours.
    h, w = source.shape
    x, y = np.floor(uv*[w, h]-.5).astype(np.int32).T
    u = (x[:, None]+[0, 1, 0, 1]).clip(0, w-1)
    v = (y[:, None]+[0, 0, 1, 1]).clip(0, h-1)
    raw = source[v, u]
    delta = np.where((raw > 0) & (raw < .998), raw*scale, np.inf)-z[:, None]
    tolerance = np.maximum(.04, .0075*z)[:, None]
    matches = np.abs(delta) <= tolerance
    hidden = delta < -tolerance
    direct, behind = matches.all(axis=1), hidden.all(axis=1)
    boundary = ~(direct | behind) & (matches | hidden).any(axis=1)
    return direct, behind, boundary


def submissions(path, pose):
    entries = {}
    for line in path.read_text().splitlines():
        fields = list(map(int, line.split()))
        if len(fields) == 8:  # 0.9.49.27 has no second per-vertex stream
            fields.append(0)
        if len(fields) not in (9, 11) or min(fields) < 0:
            raise ValueError("Invalid input count")
        n, side, alternate, omit, draws, placed, mapped, dropped, split = fields[:9]
        if n != pose:
            continue
        k = side, alternate
        if k in entries or k not in ((0, 0), (1, 0), (0, 1)):
            raise ValueError("Invalid or duplicate control")
        if len(fields) == 11:
            generated, shared = fields[9:]
            if (omit != alternate or shared > generated or generated > mapped or (omit and generated)):
                raise ValueError("Invalid generated field control")
        elif omit and (placed or mapped or split):
            raise ValueError("Unexpected input in control pass")
        if (omit not in (0, 1) or
                (not omit and dropped) or max(placed + split, mapped) > draws):
            raise ValueError("Inconsistent omission mode")
        entries[k] = (omit, draws, placed, mapped, split, *fields[9:], dropped)
    if len(entries) != 3 or entries[0, 0] != entries[1, 0]:
        raise ValueError("Missing control or unequal stereo submissions")
    a, b = entries[0, 0], entries[0, 1]
    if len(a) != len(b) or a[0] == b[0]:
        raise ValueError("Both passes use the same inputs")
    control, full = (a, b) if a[0] else (b, a)
    fields = {}
    if len(full) == 8:
        # A field-only comparison must preserve authored textures and
        # independent placements/split streams on other draws.
        generated, shared = full[5:7]
        placed, split = full[2]-control[2], full[4]-control[4]
        if (generated != control[-1] or generated != full[3]-control[3] or
                min(placed, split) < 0 or placed + split > generated):
            raise ValueError("Omissions include unrelated inputs")
        fields = dict(generated_fields=generated, shared_fields=shared)
    elif not max(full[2] + full[4], full[3]) <= control[-1] <= sum(full[2:5]):
        raise ValueError("Omission count differs from additional inputs")
    if not control[-1] or control[-1] + control[1] != full[1]:
        raise ValueError("The additional draws do not account for the control")
    return dict(native_is_control=bool(a[0]), control_draws=control[1], full_draws=full[1],
                placements=full[2], vertex_textures=full[3], split_vertices=full[4], omitted=control[-1], **fields)


def compare(eye, source, restored, baseline=None):
    """Tally every pixel in bounded strips using metres in both projections."""
    h, w = restored.shape
    if (len(eye) < 21 or not np.isfinite(eye).all() or min(eye[5:8]) <= 0 or
            eye[17] >= eye[18] or eye[19] >= eye[20] or abs(np.linalg.norm(eye[10:14])-1) > .002 or
            tuple(eye[3:5]) != source.shape[::-1] or not np.isfinite(source).all() or
            not min(h, w) or (baseline is not None and baseline.shape != restored.shape)):
        raise ValueError("Bad lens or misaligned depth dimensions")
    def valid(a):
        return np.isfinite(a).all() and a.min() >= 0 and a.max() <= 1
    if not valid(restored) or (baseline is not None and not valid(baseline)):
        raise ValueError("Invalid reverse eye depth")
    result = dict(total=h*w, evaluated=0, desktop_match=0, behind_desktop=0, boundary=0, outside=0, unconfirmed=0)
    if baseline is not None:
        result.update(new_over_empty=0, nearer=0, lost=0, receded=0)
    for lo in range(0, h, 32):
        new = restored[lo:lo+32]
        use = new > 0
        if baseline is not None:
            old = baseline[lo:lo+32]
            here = old > 0
            both = here & use
            result["lost"] += int(np.count_nonzero(here & ~use))
            fresh = use & ~here
            result["new_over_empty"] += int(np.count_nonzero(fresh))
            # Reverse Z increases towards the eye. Ignore subpixel depth
            # disagreements between surfaces already covering the same ray.
            z0 = .08 / np.maximum(old, 1.e-9)
            z1 = .08 / np.maximum(new, 1.e-9)
            tol = np.maximum(.015, .005*np.minimum(z0, z1))
            nearer = both & (z0 - z1 > tol)
            result["nearer"] += int(np.count_nonzero(nearer))
            result["receded"] += int(np.count_nonzero(both & (z1 - z0 > tol)))
            use = fresh | nearer
        y, x = np.nonzero(use)
        if not len(y):
            continue
        z = .08 / new[y, x].astype(np.float64)
        p = eye_point(x, y+lo, z, eye, w, h)
        uv, depth, inside = project(p, eye, False)
        match, hidden, edge = desktop_support(uv[inside], depth[inside], source, eye[5])
        result["evaluated"] += len(y)
        result["outside"] += int(np.count_nonzero(~inside))
        result["desktop_match"] += int(np.count_nonzero(match))
        result["behind_desktop"] += int(np.count_nonzero(hidden))
        result["boundary"] += int(np.count_nonzero(edge))
        result["unconfirmed"] += int(np.count_nonzero(~match & ~hidden & ~edge))
    return result


def study(folder, pose, overview=False):
    prefix = f"{pose:02d}-0-"
    eye = row(folder/"eyes.tsv", pose, 0)
    if len(eye) < 21 or min(eye[3:5]) <= 0 or max(eye[3:5]) > 16384:
        raise ValueError("Invalid source")
    source = flat(folder/(prefix+"depth.f32"), (int(eye[4]), int(eye[3])))
    shape = image(folder/(prefix+"native.ppm")).shape
    primary = flat(folder/(prefix+"native-depth.f32"), shape)
    if overview:
        return dict(pose=pose, population="all native pixels", pixels=compare(eye, source, primary))
    if not (folder/"complete").is_file():
        raise ValueError("Incomplete recording")
    other = row(folder/"eyes.tsv", pose, 1)
    if not np.array_equal(eye[2:8], other[2:8]):
        raise ValueError("Different source scenes in the stereo pair")
    meta = submissions(folder/"input-coverage.tsv", pose)
    alternate = flat(folder/(prefix+"alternate-depth.f32"), shape)
    full, control = (alternate, primary) if meta["native_is_control"] else (primary, alternate)
    return dict(pose=pose, population="changed native pixels", submissions=meta,
                pixels=compare(eye, source, full, control))


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("folder", type=Path)
    args.add_argument("pose", type=int, nargs="+")
    args.add_argument("--overview", action="store_true", help="Report all native pixels without an omission control")
    opt = args.parse_args()
    print(json.dumps([study(opt.folder, n, opt.overview) for n in opt.pose], indent=2))
