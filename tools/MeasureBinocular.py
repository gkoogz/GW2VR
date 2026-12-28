"""Measure left/right disagreement on simultaneously visible opaque geometry.

Requires trace-stereo and trace-pairs on a trace-windows recording. Adjacent
eyes are *not* expected to have equal pixels at equal texture coordinates.
Project each eye hit into the other eye, recheck depth, inspect both
directions. A scalar threshold is a triage cue. View-dependent highlights,
refraction, transparency and moving parts can legitimately differ. No HUD.
"""
import argparse
import collections
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureWindowMotion import EXTENT, extract, inputs, resample, transforms


def compare(left, right, to_world, from_world, shift, pad):
    """Return signed errors (other - current) and two comparison masks."""
    z, a = left
    yy, xx = np.indices(z.shape, dtype='f')
    border = (xx >= pad) & (xx < z.shape[1]-pad) & (yy >= pad) & (yy < z.shape[0]-pad)
    pos = cv2.transform(np.dstack((xx, yy)), to_world.astype('f'))*z[:, :, None]
    b, valid, _ = resample(pos, from_world, shift, *right, pad)
    mask = valid & (z > 0) & border
    paired = np.minimum(a[:, :, -2], b[:, :, -2]) >= .9999
    interior = np.maximum(a[:, :, -1], b[:, :, -1]) < .001
    return (b - a)[mask, :4], paired[mask], interior[mask]


def right_centres(pairs, lens, keys, side, windows, distance=10.0):
    """Suggested right-hand sites for a future repeat of a left trace.

    The optical axes can be hundreds of pixels apart at equal eye
    coordinates. Aim at a nominal finite range, then measure with the
    actual depth at each sample. Return None for monocular sites.
    """
    if not np.isfinite(distance) or distance <= 0 or len(keys) == 0:
        raise ValueError("Choose a positive axial distance and at least one pose")
    a, x = transforms(pairs, lens, keys, side, (0, 0), 0)
    b, y = transforms(pairs, lens, keys, side, (0, 0), 1)
    aims = []
    for offset in windows:
        site = np.r_[np.asarray(offset)+(EXTENT-1)*.5, 1.]
        points = (a @ site)*distance+x-y
        projected = np.einsum('nij,nj->ni', np.linalg.inv(b), points)
        valid = projected[:, 2] > 0
        if not np.any(valid):
            aims.append(None)
            continue
        pixel = np.median(projected[valid, :2]/projected[valid, 2:], axis=0)+.5
        if np.any((pixel < 0) | (pixel >= side)):
            aims.append(None)
        else:
            aims.append(np.rint(pixel*10000/side).astype(int).tolist())
    return aims


def measure(directory, side, patch=3, start=3200, end=12800, max_ms=80):
    if patch not in (1, 3, 5, 9):
        raise ValueError('Use a 1, 3, 5 or 9 pixel footprint')
    logs = [inputs(directory, start, end, side, max_ms, eye) for eye in (0, 1)]
    windows, pairs, lens = logs[0][:3]
    keys = np.intersect1d(logs[0][5], logs[1][5])
    if len(keys) < 3:
        raise ValueError('Need the same three or more instants for both eyes')
    rows = []
    for tile, offset in enumerate(windows):
        poses = [transforms(pairs, lens, keys, side, logs[eye][0][tile], eye) for eye in (0, 1)]
        inverse = [np.linalg.inv(t) for t, o in poses]
        groups = [collections.defaultdict(collections.Counter) for _ in range(2)]
        for j, k in enumerate(keys):
            samples = [extract(log[3][k], tile, patch, False) for log in logs]
            for i in (0, 1):
                delta, matched, interior = compare(
                    samples[i], samples[1-i], poses[i][0][j], inverse[1-i][j],
                    poses[i][1][j]-poses[1-i][1][j], patch//2+1)
                raw, lit, final, game = np.abs(delta).T
                quiet = (raw <= 3) & (game <= 3) & matched
                for name, mask in (('both', matched), ('interior', interior & quiet),
                                   ('unchanged', quiet), ('eye_only', (raw <= 3) & ~matched)):
                    n = int(mask.sum())
                    if not n:
                        continue
                    g = groups[i][name]
                    g.update(count=n, pairs=1)
                    for what, v in [('raw', raw), ('lit', lit), ('final', final), ('game', game)]:
                        if name == 'eye_only' and what == 'game':
                            continue
                        for threshold in (5, 12, 28):
                            g[what+str(threshold)] += int(np.count_nonzero(mask & (v > threshold)))
        rows.append(dict(index=tile, origin=offset.tolist(), right_origin=logs[1][0][tile].tolist(),
                         left=groups[0], right=groups[1]))
    if not any(w['left'] or w['right'] for w in rows):
        raise ValueError('No binocular overlap. Choose trace-windows-right.txt for the right-eye frustum.')
    return dict(pairs=len(keys), unpaired=sum(len(q[5])-len(keys) for q in logs),
                dropped=int(logs[0][4]), side=side, patch=patch, windows=rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--side', type=int, required=True)
    parser.add_argument('--patch', type=int, default=3)
    parser.add_argument('--start', type=float, default=3200)
    parser.add_argument('--end', type=float, default=12800)
    parser.add_argument('--max-ms', type=float, default=80)
    cv2.setNumThreads(1)
    parser.add_argument('--aim-right', metavar='METRES', type=float,
                        help='Suggest sites for another capture using the recorded frusta')
    args = vars(parser.parse_args())
    distance = args.pop('aim_right')
    if distance is None:
        result = measure(**args)
    else:
        sites, pairs, lens, _, _, keys, _ = inputs(
            args['directory'], args['start'], args['end'], args['side'], args['max_ms'], 0)
        result = dict(right_centres=right_centres(pairs, lens, keys, args['side'], sites, distance))
    print(json.dumps(result, indent=2, allow_nan=False))
