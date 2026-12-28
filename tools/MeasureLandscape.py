"""Check opaque scene stability in a stationary simulator sweep.

Use a "motion-check skyline steady-images" series/01 folder. Add "shore-sweep"
to include steep descents. The trace contains one decimated green channel
per eye. Large changes, dark areas and misses are review candidates. VFX,
shadows, parallax and a moving character can change samples too. The eye
images are captured before the headset compositor.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureJitter import frustum, load_trace
from MeasureStability import basis, capture_basis


def grid():
    """Directions fixed to the world, sampled every 0.75 degrees."""
    el, az = np.radians(np.mgrid[48:-48:-.75, -180:180:.75])
    return np.dstack((-np.sin(az)*np.cos(el), np.sin(el),
                      np.cos(az)*np.cos(el))).astype('f'), np.degrees(el[:, 0])


def eye_axes(pairs, lens, side):
    """Use the drawn eye instead of assuming it has caught up with the head."""
    cam = capture_basis(pairs, lens)
    q = np.column_stack([lens[side+k] for k in 'XYZW'])
    length = np.linalg.norm(q, axis=1)
    if not np.all(np.abs(length-1) < .01) or not np.isfinite(cam).all():
        raise ValueError('Bad eye transforms')
    q /= length[:, None]
    axis = q[:, None, :3]
    unit = np.eye(3)[None, ...]
    local = unit + 2*np.cross(axis, np.cross(axis, unit)+q[:, None, 3:]*unit)
    return local @ cam


def sample(frame, rays, screen):
    """Estimate low-frequency colour at each shared angle, excluding borders."""
    h, w = frame.shape
    uvz = cv2.transform(rays, np.asarray(screen, np.float32))
    xy = uvz[:, :, :2] / np.maximum(.01, uvz[:, :, 2:])
    x, y = xy[:, :, 0], xy[:, :, 1]
    valid = (uvz[:, :, 2] > .01) & (x >= 3) & (y >= 3) & (x < w-4) & (y < h-4)
    # A narrow filter limits single-texel changes on foliage during motion.
    value = cv2.remap(cv2.blur(frame, (5, 5)), xy, None, cv2.INTER_LINEAR)
    return value, valid


def summary(records):
    if not records:
        return dict(comparisons=0)
    data = np.array(records)
    support = data[:, 2].sum()
    return dict(comparisons=len(data), samples=int(support),
                mean_abs_change=float(data[:, 3].sum()/support),
                changed_fraction=float(data[:, 4].sum()/support),
                peak_fraction=float(np.max(data[:, 4]/data[:, 2])))


def inspect(pairs, lens, stream, eye, warmup):
    rays, elevations = grid()
    transforms = eye_axes(pairs, lens, 'lr'[eye])
    seat = np.column_stack([pairs[k] for k in 'xyz'])
    if not np.isfinite(seat).all():
        raise ValueError('Bad camera position')
    # Report elevation bands independently so a large area of sky cannot
    # dilute a brief change on the far bank.
    regions = dict(hills=elevations > 10, horizon=(elevations <= 10) & (elevations >= -3),
                   middle=(elevations < -3) & (elevations > -23), foreground=elevations <= -23)
    records, dark = [], []
    bands = {k: [] for k in regions}
    prev = None
    for row in stream:
        if row['eye'] != eye:
            continue
        n = int(row['pair'])
        t = pairs['ms'][n]
        if t < warmup:
            continue
        frame = row['image']
        dark.append(float(np.mean(frame[::5, ::5] < 5)))
        screen = np.linalg.solve(frustum(lens[n], eye, *frame.shape[::-1]), transforms[n])
        value, valid = sample(frame, rays, screen)
        if prev is not None:
            m, earlier, support = prev
            if n == m+1 and np.linalg.norm(seat[n]-seat[m]) < .08:
                delta = cv2.absdiff(value, earlier)
                joint = valid & support
                delta[~joint] = 0
                sums = np.stack([joint.sum(axis=1), delta.sum(axis=1), (delta >= 32).sum(axis=1)], axis=1)
                key = (float(t), bool(pairs['seq'][n] != pairs['seq'][m]))
                total = sums.sum(axis=0)
                if total[0] > 100:
                    records.append((*key, *total))
                for name, region in regions.items():
                    part = sums[region].sum(axis=0)
                    if part[0] > 100:
                        bands[name].append((*key, *part))
        prev = n, value, valid
    if not records:
        raise ValueError('No consecutive stationary frames in this eye')
    worst = []
    for t, changed, hits, _, jumps in sorted(records, key=lambda v: -float(v[4])/v[2]):
        if all(abs(t-event['ms']) >= 450 for event in worst):
            worst.append(dict(ms=round(t), new_scene=changed, fraction=float(jumps/hits)))
        if len(worst) >= 6:
            break
    return dict(frames=len(dark), over_one_percent_dark=sum(v > .01 for v in dark),
                peak_dark=max(dark), updated=summary([v for v in records if v[1]]),
                reused=summary([v for v in records if not v[1]]), worst=worst,
                elevations={k: summary(v) for k, v in bands.items()})


def measure(folder, warmup=500):
    if not np.isfinite(warmup) or warmup < 0:
        raise ValueError('Invalid warmup')
    pairs, lens, stream, skipped = load_trace(folder)
    return dict(skipped=skipped, warmup_ms=warmup,
                **{side: inspect(pairs, lens, stream, i, warmup)
                   for i, side in enumerate(('left', 'right'))})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--warmup', type=float, default=500)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    print(json.dumps(measure(args.folder, args.warmup), indent=2, allow_nan=False))
