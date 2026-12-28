"""Separate rigid scene jumps from local material or coverage changes.

Read a stationary simulator's compare-hits + trace-windows.txt series. To
distinguish a new scene from additional stereo pairs use trace-pairs.
The analyzer tracks raw opaque features, before the lighting pass. It fits
a rigid motion on half the tracks and measures it on the other half.
A low held-out error on *static* objects suggests camera disagreement.
Motion of a whole group of actors, weak depth diversity, and obscured or
repetitive textures can fool this test. It is never a camera input.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureExcess import decode
from MeasureJitter import motion, projected
from MeasureStability import capture_basis
from MeasureWindowMotion import EXTENT, inputs, transforms


def rigid_motion(points, target, matrices, train):
    """Estimate one rotation and translation on a subset. Units are metres."""
    if (points.ndim != 2 or points.shape[1] != 3 or target.shape != (len(points), 2)
            or matrices.shape != (len(points), 3, 3) or train.shape != (len(points),)
            or train.dtype != bool or np.count_nonzero(train) < 6 or np.all(train)
            or not all(np.isfinite(t).all() for t in (points, target, matrices))):
        raise ValueError('Need finite independent training and evaluation tracks')

    def error(xyz):
        h = np.einsum('nij,nj->ni', matrices, xyz)
        if not (h[:, 2] > .01).all():
            raise ValueError('Point behind camera')
        xy = h[:, :2] / h[:, 2:]
        j = (matrices[:, :2] - xy[:, :, None]*matrices[:, 2:]) / h[:, 2:, None]
        return target - xy, j

    r, t = np.eye(3), np.zeros(3)
    residual, jac = error(points)
    before = np.linalg.norm(residual, axis=1)
    # First solve is unweighted. Subsequent Huber fits reduce the influence
    # of independently moving details. No evaluation track affects the fit.
    weights = np.ones(train.sum())
    unit = np.broadcast_to(np.eye(3), (train.sum(), 3, 3))
    for _ in range(8):
        spun = points[train] @ r.T
        d = np.cross(unit, spun[:, None]).transpose(0, 2, 1)
        system = jac[train] @ np.concatenate((d, unit), axis=2)
        a = system.reshape(-1, 6)
        b = residual[train].ravel()
        w = np.repeat(weights, 2)
        step, _, rank, _ = np.linalg.lstsq(a*w[:, None], b*w, rcond=1.e-7)
        if rank < 6 or not np.isfinite(step).all():
            raise ValueError('Degenerate tracks')
        r = cv2.Rodrigues(step[:3])[0] @ r
        t += step[3:]
        residual, jac = error(points @ r.T + t)
        weights = np.maximum(1., np.linalg.norm(residual[train], axis=1)/.18)**-.5
        if np.linalg.norm(step) < 1.e-8:
            break
    return r, t, before[~train], np.linalg.norm(residual[~train], axis=1)


def sample_tracks(patches, sequence, adjacent, repeated):
    # Tracked corners and depths start on the same ray. The only
    # predictor for Lucas-Kanade is the eye's known angular movement.
    for j in np.flatnonzero(adjacent):
        if bool(sequence[j] == sequence[j+1]) != repeated:
            continue
        groups = []
        for pixel, m, inv, o in patches:
            prediction = inv[j+1] @ m[j]
            a = pixel(j, 'opaque')[..., 3].copy()
            b = pixel(j+1, 'opaque')[..., 3].copy()
            flow = motion(a, b, prediction, limit=70)
            if len(flow) < 3:
                continue
            depths = decode(pixel(j, 'hits'))[0]
            x, y = np.rint(flow[:, :2]).astype(int).T
            z = depths[y, x]
            valid = z > 0
            uv = flow[valid, :2]
            if len(uv) < 3:
                continue
            p = (np.c_[uv, np.ones(len(uv))] @ m[j].T) * z[valid, None] + o[j] - o[j+1]
            # MeasureJitter reports flow errors in units of four pixels
            # per tracked pixel for its decimated images. Here it is 1:1.
            v = projected(prediction, uv) + flow[valid, 2:]/4
            groups.append((p, v, np.broadcast_to(inv[j+1], (len(p), 3, 3)), np.arange(len(p)) % 2 == 0))
        if len(groups) >= 2 and sum(len(g[0]) for g in groups) >= 20:
            yield j+1, len(groups), (np.concatenate(items) for items in zip(*groups))


def measure(directory, side, start=3200, end=12800, max_ms=80, repeated=False, details=False, eye=0):
    windows, pairs, lens, data, dropped, keys, adjacent = inputs(directory, start, end, side, max_ms, eye)
    if repeated and not (directory/'trace-pairs').is_file():
        raise ValueError('Repeated pairs require trace-pairs')
    frames = capture_basis(pairs[keys], lens[keys])
    patches = []
    for i, offset in enumerate(windows):
        m, origins = transforms(pairs, lens, keys, side, offset, eye)
        x, y = (i % 2)*EXTENT, (i // 2)*EXTENT

        def pixel(j, field, x=x, y=y):
            return data[keys[j]][field][y:y+EXTENT, x:x+EXTENT]

        patches.append((pixel, m, np.linalg.inv(m), origins))
    rows, rejected = [], 0
    sequence = pairs['seq'][keys]
    for i, count, tracks in sample_tracks(patches, sequence, adjacent, repeated):
        try:
            rotation, translation, before, after = rigid_motion(*tracks)
        except ValueError:
            rejected += 1
            continue
        k = keys[i]
        f = lens[k]
        camera = np.array([f['cam'+c] for c in 'XYZ'])
        avatar = np.array([f['avatar'+c] for c in 'XYZ'])
        delta = avatar - camera
        forward = -frames[i, 2]
        horiz = forward[[0, 2]]
        if horiz @ horiz < .01:
            rejected += 1
            continue
        reach = (horiz @ delta[[0, 2]]) / (horiz @ horiz)
        pivot = avatar.copy()
        pivot[1] = camera[1] + reach*forward[1]

        def shift(pos):
            return np.linalg.norm((rotation-np.eye(3)) @ (pos-origins[i]) + translation)*1000

        angle = np.degrees(frames[i] @ cv2.Rodrigues(rotation)[0].ravel())
        rows.append(dict(pair=int(k), ms=float(pairs['ms'][k]), patches=count, test_corners=len(before),
                         error_px=float(np.median(before)), fitted_px=float(np.median(after)),
                         tilt_deg=float(np.linalg.norm(angle[:2])), roll_deg=abs(float(angle[2])),
                         at_camera_mm=float(shift(camera)), at_pivot_mm=float(shift(pivot))))
    if not rows:
        raise ValueError('No sufficiently distributed tracks')
    out = dict(eye=eye, held_out=True, repeated=repeated, fits=len(rows), rejected=rejected, dropped=int(dropped))
    for k in ('error_px', 'fitted_px', 'tilt_deg', 'roll_deg', 'at_camera_mm', 'at_pivot_mm'):
        out[k] = dict(zip(('median', 'p90', 'p99', 'max'), np.percentile([r[k] for r in rows], [50, 90, 99, 100]).tolist()))
    out['worst'] = max(rows, key=lambda r: r['error_px'])
    if details:
        out['intervals'] = rows
    return out


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--side', type=int, required=True)
    parser.add_argument('--start', type=float, default=3200)
    parser.add_argument('--end', type=float, default=12800)
    parser.add_argument('--max-ms', type=float, default=80)
    parser.add_argument('--repeated', action='store_true')
    parser.add_argument('--details', action='store_true')
    parser.add_argument('--eye', type=int, choices=(0, 1), default=0)
    print(json.dumps(measure(**vars(parser.parse_args())), indent=2, allow_nan=False))
