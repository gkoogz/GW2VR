"""Compare the same desktop points across repeated stereo visibility takes.

Use the SAME character position and head path on each take. Every take
in turn supplies the reference, so changing the game camera does not
change the sample set in just one column. No cross-run color assumption
is made. Animated objects and LOD changes can still disagree in depth.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path

import numpy as np

from CompareWorld import camera, change_camera, classifier, flat, image, project, row
from VisibilityAudit import source_grid, outside_grid, pair_metrics


def eye_origin(eye, source):
    basis, origin = camera(source)
    return eye[14:17] @ basis + origin


def eye_front(eye, source):
    # Rotate the -Z eye ray before changing to GW2 world axes.
    v = np.array([0., 0., -1.])
    q = eye[10:13]
    w = v + 2*np.cross(q, np.cross(q, v)+eye[13]*v)
    return w @ camera(source)[0]


class Take:
    def __init__(self, path):
        if not (path/"complete").is_file():
            raise ValueError(f"Incomplete take in {path}")
        self.pairs = pair_metrics(path)
        self.path, self.frames, self.views = path, {}, {}
        for n in range(12):
            e = row(path/"eyes.tsv", n, 0)
            c = row(path/"camera.tsv", n)
            if len(e) < 21 or len(c) < 11 or min(e[3:5]) < 5 or min(e[5:8]) <= 0:
                raise ValueError(f"Invalid source at {path} pose {n}")
            basis, _ = camera(c)
            if not np.allclose(basis@basis.T, np.eye(3), atol=.002):
                raise ValueError(f"Invalid source axes at {path} pose {n}")
            d = flat(path/f"{n:02d}-0-depth.f32", (int(e[4]), int(e[3])))
            self.frames[n] = e, c, d
            if n == 0:  # The startup sample has no visible-depth attachment.
                continue
            for j in range(2):
                tag = f"{n:02d}-{j}"
                shape = image(path/f"{tag}-final.ppm").shape
                r = row(path/"eyes.tsv", n, j)
                if (len(r) < 21 or not np.array_equal(e[2:8], r[2:8]) or
                        r[17] >= r[18] or r[19] >= r[20] or
                        abs(np.linalg.norm(r[10:14])-1) > .002):
                    raise ValueError(f"Invalid eye in {path} at {tag}")
                z = flat(path/f"{tag}-visible-depth.f32", shape)
                if not np.isfinite(z).all() or z.min() < 0 or z.max() > 1:
                    raise ValueError(f"Invalid eye depth in {path} at {tag}")
                self.views[n, j] = r, z

    def verify_match(self, other):
        for (n, j), (a, _) in self.views.items():
            b, _ = other.views[n, j]
            ca, cb = self.frames[n][1], other.frames[n][1]
            if (np.linalg.norm(eye_origin(a, ca)-eye_origin(b, cb)) > .15 or
                    eye_front(a, ca) @ eye_front(b, cb) < np.cos(np.deg2rad(4)) or
                    not np.allclose(a[17:21], b[17:21], atol=.005)):
                raise ValueError(f"Different seat, turn or optics at pose {n} eye {j} in {other.path}")


def witnessed(points, source, frames, pose):
    """Require the same face across four pixels in another desktop pose."""
    seen = np.zeros(len(points), dtype=bool)
    for idx in (pose-1, pose+1):
        if idx not in frames:
            continue
        eye, c, d = frames[idx]
        uv, z, v = project(change_camera(points, source, c), eye, False)
        seen[v] |= classifier(uv[v], z[v], d, eye[5])[2]
    return points[seen]


def compare_points(points, source, n, j, takes):
    """Use a common visible set and report exclusions for transparency."""
    inside = np.ones(len(points), bool)
    hidden = np.zeros(len(points), bool)
    counts = np.zeros((len(takes), len(points), 4), bool)
    for i, t in enumerate(takes):
        te, tc, _ = t.frames[n]
        r, eye = t.views[n, j]
        p = change_camera(points, source, tc)
        uv, z, ok = project(p, r)
        same, near, _, y, x = classifier(uv, z, eye)
        inside &= ok
        hidden |= near
        _, _, direct = project(p, te, False)
        counts[i, :, 0] = ~same
        counts[i, :, 1] = ~same & (eye[y, x] == 0)
        counts[i, :, 2] = ~direct
        counts[i, :, 3] = ~direct & ~same
    return inside, hidden, counts


def evaluate(ref, takes, columns):
    points = {n: source_grid(d, e, columns) for n, (e, c, d) in ref.frames.items()}
    groups = {}
    for n in range(1, 12):
        _, c, _ = ref.frames[n]
        for group, p in (("current", witnessed(points[n], c, ref.frames, n)),
                         ("future", outside_grid(n, ref.frames, points, 1)),
                         ("prior", outside_grid(n, ref.frames, points, -1))):
            if not len(p):
                continue
            for j in range(2):
                inside, hidden, counts = compare_points(p, c, n, j, takes)
                _, z, _ = project(p, ref.views[n, j][0])
                for band, mask in (("near", z <= 45), ("distant", z > 45)):
                    eligible = inside & mask
                    use = eligible & ~hidden
                    record = groups.setdefault(f"{group}_{band}", np.zeros((len(takes), 6), np.int64))
                    record[:, 0] += use.sum()
                    record[:, 1] += (eligible & hidden).sum()
                    record[:, 2:] += counts[:, use].sum(axis=1)
    rows = ("tested", "occlusion_excluded", "missing", "empty_depth", "outside_desktop", "missing_outside")
    groups["all"] = sum(groups.values(), np.zeros((len(takes), 6), np.int64))
    return {key: [dict(zip(rows, vals)) for vals in group.tolist()] for key, group in groups.items()}


def study(paths, columns=240):
    if not 2 <= len(paths) <= 6 or not 16 <= columns <= 1024:
        raise ValueError("Supply 2 to 6 takes and 16 to 1024 columns")
    takes = [Take(p) for p in paths]
    for t in takes[1:]:
        takes[0].verify_match(t)
    return dict(columns=columns, near_axial_m=45, paths=[str(p) for p in paths],
                pairs=[t.pairs for t in takes],
                by_reference=[evaluate(t, takes, columns) for t in takes])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("takes", type=Path, nargs="+")
    parser.add_argument("--columns", type=int, default=240)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    result = json.dumps(study(args.takes, args.columns), indent=2)
    if args.out:
        args.out.write_text(result+"\n", encoding="utf-8")
    else:
        print(result)
