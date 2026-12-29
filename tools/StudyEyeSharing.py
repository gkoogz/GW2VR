"""Screen sample-sharing ideas on private MotionSight captures. Writes no images."""
import argparse
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
import re

import numpy as np

from MotionEdges import fields, plane


@dataclass
class Eye:
    pose: np.ndarray
    rgb: np.ndarray
    depth: np.ndarray
    solid: np.ndarray


def read_pair(path):
    name = re.fullmatch(r"sight-(\d+)-\d+\.bin", path.name)
    if name and (path.parent / ("reference-" + name[1])).exists():
        raise ValueError("The second view was moved for a reference test")
    pair = []
    with path.open("rb") as stream:
        magic, version, fmt, seconds = fields(stream, 4)
        if (magic != b"GW2STEREO" or version != b"1" or int(fmt) not in (29, 91)
                or not np.isfinite(float(seconds))):
            raise ValueError("Expected MotionSight stereo v1")
        for _ in range(2):
            w, h, separate = map(int, fields(stream, 3))
            poses = np.array([fields(stream, 11), fields(stream, 11)], dtype=float)
            if separate not in (0, 1) or not np.isfinite(poses).all():
                raise ValueError("Invalid eye header")
            # The later display transform describes a different grid.
            pose = poses[0]
            if (abs(np.linalg.norm(pose[3:7])-1) > .005 or pose[8]-pose[7] < .001
                    or pose[10]-pose[9] < .001 or np.abs(pose[7:]).max() > 128):
                raise ValueError("Invalid render transform")
            rgb = plane(stream, w, h, "<u4").view(np.uint8).reshape(h, w, 4)[:, :, :3]
            depth = plane(stream, w, h, "<f2").astype(float)
            solid = plane(stream, w, h, "<f2") if separate else depth
            pair.append(Eye(pose, rgb, depth, solid))
        if stream.read(4) != b"END":
            raise ValueError("Incomplete or trailing capture data")
    return pair


def axes(pose):
    x, y, z, w = pose[3:7] / np.linalg.norm(pose[3:7])
    return np.array([[1-2*(y*y+z*z), 2*(x*y+z*w), 2*(x*z-y*w)],
                     [2*(x*y-z*w), 1-2*(x*x+z*z), 2*(y*z+x*w)],
                     [2*(x*z+y*w), 2*(y*z-x*w), 1-2*(x*x+y*y)]])


_c = np.arange(256) / 255.
LINEAR = np.where(_c <= .04045, _c / 12.92, ((_c + .055) / 1.055)**2.4)


def compare(a, b, stride=8):
    """At a's depth hits, predict its color from b. No occluded history."""
    if stride < 1:
        raise ValueError("Expected a positive stride")
    h, w = a.depth.shape
    bh, bw = b.depth.shape
    start = max(1, stride // 2)
    y, x = np.mgrid[start:h-1:stride, start:w-1:stride].reshape(2, -1)
    hit = a.depth[y, x] > 0
    out = Counter(points=x.size, hits=int(hit.sum()))
    y, x = y[hit], x[hit]
    z = .08 / a.depth[y, x]
    l, r, d, u = a.pose[7:]
    xyz = np.column_stack((l+(r-l)*(x+.5)/w, u+(d-u)*(y+.5)/h, -np.ones_like(z)))
    other = ((xyz*z[:, None]) @ axes(a.pose) + (a.pose[:3]-b.pose[:3])) @ axes(b.pose).T
    l, r, d, u = b.pose[7:]
    bz = -other[:, 2]
    px = (other[:, 0]/np.maximum(bz, 1e-8)-l)*bw/(r-l)-.5
    py = (u-other[:, 1]/np.maximum(bz, 1e-8))*bh/(u-d)-.5
    inside = (bz > 0) & (px >= 0) & (py >= 0) & (px < bw-1) & (py < bh-1)
    out["inside"] = int(inside.sum())
    px, py, bz, x, y, z = [v[inside] for v in (px, py, bz, x, y, z)]
    offset = np.hypot(px-np.rint(px), py-np.rint(py))
    for key, radius in (("aligned", 1e-5), ("close", .1), ("quarter", .25)):
        out[key] = int((offset <= radius).sum())

    def matches(eye, i, j, expected):
        dep = eye.depth[j, i]
        return ((dep > 0) & (dep == eye.solid[j, i])
                & (np.abs(.08/np.maximum(dep, 1e-12)-expected) <= np.maximum(.02, .01*expected)))

    ok = matches(a, x, y, z)
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        ok &= matches(a, x+dx, y+dy, z)
    bx, by = px.astype(int), py.astype(int)
    fx, fy = px-bx, py-by
    color = np.zeros((len(x), 3))
    for dx, wx in enumerate((1-fx, fx)):
        for dy, wy in enumerate((1-fy, fy)):
            ok &= matches(b, bx+dx, by+dy, bz)
            color += LINEAR[b.rgb[by+dy, bx+dx]] * (wx*wy)[:, None]
    out["supported"] = int(ok.sum())
    linear = color[ok]
    encoded = np.where(linear <= .0031308, 12.92*linear, 1.055*linear**(1./2.4)-.055)
    delta = np.abs(np.rint(255*encoded)-a.rgb[y[ok], x[ok]]).max(axis=1)
    for k in (0, 8, 20):
        out["over"+str(k)] = int((delta > k).sum())
    return out


def main():
    arg = argparse.ArgumentParser(description=__doc__)
    arg.add_argument("files", nargs="+", type=Path)
    arg.add_argument("--stride", type=int, default=8)
    arg.add_argument("--self", action="store_true", help="test each view against itself")
    args = arg.parse_args()
    if args.stride < 2:
        arg.error("Use a stride of at least 2 for bounded memory")
    counts = Counter()
    for path in args.files:
        left, right = read_pair(path)
        for a, b in ((left, right), (right, left)):
            counts.update(compare(a, a if args.self else b, args.stride))
    print(len(args.files), "pairs, both directions")
    for key, value in counts.items():
        base = "supported" if key.startswith("over") else "points" if key in ("points", "hits") else "hits"
        pct = f"{100*value/counts[base]:.5f}%" if counts[base] else "unavailable"
        print(f"{key:12} {value:10d}  {pct:>12} of {base}")


if __name__ == "__main__":
    main()
