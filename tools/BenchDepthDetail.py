"""TD-06. Check visible texture registration, separate from the pose and dye tests.

Integer shift of a textured patch in the native image relative to its
replay counterpart. Comparison is in 640-square proof pixels. This is
not an optical flow estimate of the player's motion. Unmatched details
do not vote for zero. No screenshots or private coordinates in output.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from BenchDepthCamera import measure


PATCH = 5  # 11 by 11
SEARCH = 4
GRID = 11
OFFSETS = np.arange(-SEARCH, SEARCH+1)
DY, DX = (x.ravel() for x in np.meshgrid(OFFSETS, OFFSETS, indexing="ij"))


def luma(rgb):
    return np.einsum("ijk,k->ij", rgb, np.array([.2126, .7152, .0722], np.float32))


def patches(pixels):
    return np.lib.stride_tricks.sliding_window_view(pixels, (2*PATCH+1, 2*PATCH+1))


def normalize(samples):
    data = samples - samples.mean(axis=(-1, -2), keepdims=True)
    rms = np.sqrt(np.mean(data**2, axis=(-1, -2)))
    return data / np.maximum(rms, .001)[..., None, None], rms


def search(source, target, y, x):
    # Batch to bound peak memory, without forming a whole image cost volume.
    centers, texture = normalize(source[y-PATCH, x-PATCH])
    trial, trial_rms = normalize(target[(y-PATCH)[:, None]+DY, (x-PATCH)[:, None]+DX])
    scores = np.einsum("nij,naij->na", centers, trial) / ((2*PATCH+1)**2)
    scores[trial_rms < 6.] = -2
    best = scores.argmax(axis=1)
    first, second = np.partition(scores, -2, axis=1)[:, ::-1][:, :2].T
    ok = (first >= .8) & ((first-second) >= .035) & (texture >= 6.)
    return DY[best], DX[best], ok, texture >= 6.


def match(control, native, interior):
    if (control.shape != native.shape or control.shape != interior.shape or
            interior.dtype != np.bool_ or control.ndim != 2):
        raise ValueError("Expected matching images and interior")
    # Reserve both the forward and reverse searches even if the first is
    # at its limit. The nominal patch and every candidate must be native.
    r = PATCH + 2*SEARCH
    h, w = interior.shape
    y, x = np.mgrid[r:h-r:GRID, r:w-r:GRID].reshape(2, -1)
    inside = np.lib.stride_tricks.sliding_window_view(interior, (2*r+1, 2*r+1))
    valid = inside[y-r, x-r].all(axis=(-1, -2))
    y, x = y[valid], x[valid]
    a, b = patches(control), patches(native)
    total, textured = len(x), 0
    rows = []
    for i in range(0, total, 64):
        by, bx = y[i:i+64], x[i:i+64]
        dy, dx, good, texture = search(a, b, by, bx)
        textured += int(texture.sum())
        if not good.any():
            continue
        by, bx, dy, dx = (arr[good] for arr in (by, bx, dy, dx))
        ry, rx, back, _ = search(b, a, by+dy, bx+dx)
        keep = back & (rx == -dx) & (ry == -dy)
        # Keep side assignment for aggregate statistics only.
        rows.append(np.column_stack([dx, dy, bx < w/2])[keep])
    return total, textured, np.concatenate(rows) if rows else np.empty((0, 3), dtype=int)


def levels(control, native, interior, exterior):
    # Restrict the estimate to smooth patches. In the surround-only
    # picture a 3x3 neighborhood, including the outside neighbor, must
    # span <= 8 codes. In the composite test only the native side of the
    # crossing. Common local texture in the surround is the control.
    h, w = interior.shape
    if (not h or not w or interior.shape != exterior.shape or
            control.shape != interior.shape or native.shape != interior.shape or
            np.any(interior & exterior)):
        raise ValueError("Invalid edge inputs")
    near = np.lib.stride_tricks.sliding_window_view
    core = np.s_[1:-1, 1:-1]
    adj = exterior[:-2, 1:-1] | exterior[2:, 1:-1] | exterior[1:-1, :-2] | exterior[1:-1, 2:]
    points = interior[core] & adj
    if not points.any():
        return np.empty(0)
    local = near(control, (3, 3))[points]
    other = near(native, (3, 3))[points]
    use = near(interior, (3, 3))[points]
    lo = np.min(other, axis=(-1, -2), where=use, initial=np.inf)
    hi = np.max(other, axis=(-1, -2), where=use, initial=-np.inf)
    ok = (np.ptp(local, axis=(-1, -2)) <= 8.) & (hi-lo <= 8.) & (use.sum(axis=(-1, -2)) >= 3)
    return (other[ok, 1, 1] - local[ok, 1, 1])


def summary(samples):
    total = sum(item[0] for item in samples)
    textured = sum(item[1] for item in samples)
    shifts = np.concatenate([item[2] for item in samples])
    flat = np.concatenate([item[3] for item in samples])
    report = dict(tested=total, textured=textured, accepted=len(shifts),
                  rejectedTextured=textured-len(shifts), flatPixels=len(flat))
    if len(shifts):
        dx, dy, left = shifts.T
        report.update(zero=int(((dx == 0) & (dy == 0)).sum()),
                      overOne=int(((np.abs(dx) > 1) | (np.abs(dy) > 1)).sum()),
                      dxMedian=float(np.median(dx)), dyMedian=float(np.median(dy)))
        for half, mask in (("leftHalf", left == 1), ("rightHalf", left == 0)):
            if mask.any():
                report[half] = dict(n=int(mask.sum()), dx=float(np.median(dx[mask])),
                                    dy=float(np.median(dy[mask])))
    if len(flat):
        report.update(flatShift=round(float(np.median(flat)), 2),
                      flatAbsolute=round(float(np.median(abs(flat))), 2),
                      flatUnder8=int((abs(flat) < 8).sum()),
                      flatDarker16=int((flat <= -16).sum()),
                      flatBrighter16=int((flat >= 16).sum()))
    return report


def inspect_detail(directory, scale, stereo):
    groups, marks = [[], []], []
    def compare(row, control, hybrid, interior, exterior):
        a, b = luma(control), luma(hybrid)
        item = (*match(a, b, interior), levels(a, b, interior, exterior))
        groups[row["eye"]].append(item)
        marks.append(dict(mark=row["mark"], eye=row["eye"], **summary([item])))
    stats = measure(directory, scale, stereo, observer=compare)
    return dict(revision=stats["revision"], aligned=stats["aligned"],
                marks=marks, eyes=[summary(side) for side in groups],
                all=summary(groups[0]+groups[1]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--scale", type=float, required=True)
    parser.add_argument("--stereo", type=float, required=True)
    args = parser.parse_args()
    print(json.dumps(inspect_detail(args.directory, args.scale, args.stereo),
                     indent=2, allow_nan=False))
