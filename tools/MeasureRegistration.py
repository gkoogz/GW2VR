"""Measure actual scene motion in two saved stereo pairs.

Known poses can look perfectly steady while the drawn image slips. Track
textured points in both eyes, fit only a yaw and pitch adjustment to half
the left image's tiles, then evaluate the untouched tiles of both eyes.
Reads simulator captures locally. Reports only aggregate statistics.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from scipy.ndimage import map_coordinates, maximum_filter, minimum_filter, sobel, uniform_filter
from scipy.optimize import least_squares
from scipy.spatial.transform import Rotation

from MeasureStability import basis, capture_basis


class View:
    """Eye transform relative to a GW2 orbit. Use the submitted asymmetric tangents."""

    def __init__(self, row, pair, scene, size):
        self.yaw, self.pitch = float(pair["cy"]), float(pair["cp"])
        self.origin = np.array([scene["cam" + k] for k in "XYZ"])
        avatar = np.array([scene["avatar" + k] for k in "XYZ"])
        self.head = Rotation.from_quat(row[10:14]).as_matrix().T
        self.offset = row[14:17]
        self.step = (row[[18, 19]] - row[[17, 20]]) / size
        self.zero = row[[17, 20]] + .5 * self.step
        self.base = capture_basis(pair, scene)[0]
        self.bank = self.base @ basis(self.yaw, self.pitch)[0].T
        back = self.base[2, [0, 2]]
        if not back @ back > .05**2:
            raise ValueError("Vertical orbit has no reliable horizontal reach")
        self.reach = (self.origin - avatar)[[0, 2]] @ back / (back @ back)
        if (not 0 < self.reach <= 42 or not np.isfinite(row[10:21]).all()
                or self.step[0] <= 0 or self.step[1] >= 0):
            raise ValueError("Requires a third-person orbit and valid eye tangents")

    def axes(self, change):
        return self.bank @ basis(self.yaw + change[0], self.pitch + change[1])[0]

    def pose(self, change=(0, 0)):
        axes = self.axes(change)
        camera = self.origin + self.reach * (axes[2] - self.base[2])
        return self.head @ axes, camera + self.offset @ axes

    def points(self, pixels, depth):
        rotation, position = self.pose()
        rays = np.c_[pixels * self.step + self.zero, -np.ones(len(pixels))]
        return (rays * depth[:, None]) @ rotation + position

    def project(self, world, change=(0, 0)):
        rotation, position = self.pose(change)
        v = (world - position) @ rotation.T
        depth = -v[:, 2]
        xy = (v[:, :2] / np.maximum(depth[:, None], 1.e-8) - self.zero) / self.step
        return xy, depth


def stereo_views(folder, size):
    pairs = np.genfromtxt(folder / "pairs.tsv", names=True, ndmin=1)
    scenes = np.genfromtxt(folder / "frusta.tsv", names=True, ndmin=1)
    rows = np.loadtxt(folder / "eyes.tsv", ndmin=2)
    if (len(pairs) != len(scenes) or not len(pairs) or rows.shape[1] < 21 or
            not np.array_equal(pairs["seq"], scenes["seq"]) or
            not np.array_equal(pairs["tick"], scenes["tick"])):
        raise ValueError("Capture timelines disagree")
    poses = [np.column_stack([scenes[side + k] for k in "XYZWxyz"]) for side in "lr"]
    views = {}
    for frame in np.unique(rows[:, 0]):
        both = rows[rows[:, 0] == frame]
        both = both[both[:, 1].argsort()]
        if len(both) != 2 or list(both[:, 1]) != [0, 1] or both[0, 2] != both[1, 2]:
            raise ValueError("Incomplete stereo capture")
        # Sequence alone repeats over multiple XR pairs. Match both actual poses.
        error = np.maximum.reduce([np.max(abs(p - row[10:17]), axis=1)
                                   for p, row in zip(poses, both)])
        error[pairs["seq"] != both[0, 2]] = np.inf
        index = int(np.argmin(error))
        if not error[index] < 1.e-4:
            raise ValueError(f"Eye pose has no matching frustum at {frame:g}")
        views[int(frame)] = [View(row, pairs[index], scenes[index], size) for row in both]
    return views


def corners(image, depth, spacing, smooth=False):
    if spacing < 4:
        raise ValueError("Spacing must be at least four")
    thumb = image[::2, ::2]
    x, y = sobel(thumb, axis=1), sobel(thumb, axis=0)
    xx, yy, xy = (uniform_filter(a, 5) for a in (x * x, y * y, x * y))
    contrast = (xx + yy) - np.hypot(xx - yy, 2 * xy)
    z = depth[::2, ::2]
    ok = (contrast >= maximum_filter(contrast, spacing)) & (contrast > 400) & (z > 0)
    ok &= np.isfinite(z)
    if smooth:
        ok &= maximum_filter(z, 5) - minimum_filter(z, 5) < .08 * z
    ok[:12] = ok[-12:] = False
    ok[:, :12] = ok[:, -12:] = False
    y, x = np.nonzero(ok)
    return np.c_[x * 2, y * 2]


def patch(src, dst, ref, image, xy, depth, initial, half, pad, step):
    """Subpixel normalized correlation on the reference grid after reprojection."""
    radius = half + pad
    box = np.arange(-radius, radius + 1)
    grid = np.stack(np.meshgrid(box, box), axis=-1) * step
    k = len(xy)
    lookup = xy[:, None, None, :] + initial[:, None, None, :] + grid
    projected, _ = dst.project(src.points(lookup.reshape(-1, 2), np.repeat(depth, len(box)**2)))
    samples = map_coordinates(image, projected[:, ::-1].T, order=1).reshape(k, len(box), len(box))
    core = xy[:, None, None, :] + grid[pad:-pad, pad:-pad]
    a = ref[core[..., 1], core[..., 0]]
    a -= a.mean((1, 2), keepdims=True)
    a /= np.maximum(np.sqrt((a*a).sum((1, 2), keepdims=True)), 1)
    width = 2 * half + 1
    b = np.lib.stride_tricks.sliding_window_view(samples, (width, width), axis=(1, 2))
    den = np.einsum('ijklm,ijklm->ijk', b, b) - b.sum((3, 4))**2 / width**2
    corr = np.einsum('ilm,ijklm->ijk', a, b) / np.maximum(np.sqrt(np.maximum(0, den)), .01)
    i = np.arange(k)
    yy, xx = np.unravel_index(corr.reshape(k, -1).argmax(1), corr.shape[1:])
    peak = corr[i, yy, xx]
    move = initial + step * (np.c_[xx, yy] - pad)
    if step == 1:
        for axis in range(2):
            hi = corr[i, np.minimum(2*pad, yy+axis), np.minimum(2*pad, xx+1-axis)]
            lo = corr[i, np.maximum(0, yy-axis), np.maximum(0, xx-1+axis)]
            move[:, axis] += np.clip(.5 * (hi - lo) / np.maximum(2*peak - hi - lo, 1.e-6), -.5, .5)
    return move, peak


def track(src, dst, ref, image, xy, depth, threshold=.86):
    """Find correspondences once, before fitting any correction."""
    pos, z = dst.project(src.points(xy, depth))
    ok = (z > .18) & (pos > 35).all(1) & (pos < np.array(image.shape)[::-1] - 36).all(1)
    xy, depth = xy[ok], depth[ok]
    matched = []
    for i in range(0, len(xy), 128):
        pts, dist = xy[i:i+128], depth[i:i+128]
        guess = np.zeros(pts.shape)
        guess, _ = patch(src, dst, ref, image, pts, dist, guess, 4, 7, 2)
        shift, score = patch(src, dst, ref, image, pts, dist, guess, 6, 2, 1)
        observed, _ = dst.project(src.points(pts + shift, dist))
        matched.append(np.c_[pts, dist, observed, score][score > threshold])
    return np.vstack(matched) if matched else np.empty((0, 6))


def tiles(matches):
    return (matches[:, 0] // 192 + matches[:, 1] // 192) % 2 == 0


def diagnose(src, destinations, left, right, minimum=30):
    def delta(angles, dst, subset):
        points = src.points(subset[:, :2], subset[:, 2])
        expected, _ = dst.project(points, angles)
        return (expected - subset[:, 3:5]).ravel()

    training = left[tiles(left)]
    holdout = [m[~tiles(m)] for m in (left, right)]
    if min(len(training), *(len(m) for m in holdout)) < minimum:
        raise ValueError("Insufficient independent feature matches")
    model = least_squares(delta, np.zeros(2), args=(destinations[0], training),
                          loss="cauchy", f_scale=2, bounds=(-.125, .125))
    if not model.success:
        raise ValueError("Orbit fit failed")
    result = {"left_fit_features": len(training),
              "orbit_correction_degrees": np.degrees(model.x).round(5).tolist()}
    for key, dst, m in zip(("left", "right"), destinations, holdout):
        metrics = {"held_out_features": len(m)}
        for name, offset in (("reported", (0, 0)), ("fitted", model.x)):
            errors = np.linalg.norm(delta(offset, dst, m).reshape(-1, 2), axis=1)
            metrics[name] = {"median_px": round(float(np.median(errors)), 3),
                             "p90_px": round(float(np.percentile(errors, 90)), 3),
                             "within_2_px": int((errors <= 2).sum())}
        result[key] = metrics
    return result


def check(folder, reference, compare, spacing=17, smooth=False):
    def read(number, side):
        with Image.open(folder / f"{number:02}-{side}-final.ppm") as image:
            return np.array(image.convert("L"), np.float32)

    if reference == compare:
        raise ValueError("Use two different frames")
    ref = read(reference, 0)
    data = np.fromfile(folder / f"{reference:02}-0-native-depth.f32", dtype="<f4").reshape(ref.shape)
    frames = stereo_views(folder, ref.shape[::-1])
    src = frames[reference][0]
    xy = corners(ref, data, spacing, smooth)
    depth = .08 / data[xy[:, 1], xy[:, 0]]
    matches = []
    for side, dst in enumerate(frames[compare]):
        img = read(compare, side)
        if img.shape != ref.shape:
            raise ValueError("Eye dimensions changed")
        matches.append(track(src, dst, ref, img, xy, depth))
    report = diagnose(src, frames[compare], *matches)
    report.update(reference=reference, comparison=compare, candidate_points=len(xy),
                  matches=[len(m) for m in matches])
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("reference", type=int)
    parser.add_argument("compare", type=int, nargs="+")
    parser.add_argument("--spacing", type=int, default=17)
    parser.add_argument("--smooth", action="store_true", help="Exclude depth discontinuities")
    args = parser.parse_args()
    for frame in args.compare:
        print(json.dumps(check(args.folder, args.reference, frame, args.spacing, args.smooth),
                         allow_nan=False))
