"""Attribute large brightness changes to passes in the simulator.

Use a series folder with pass-trace, steady-images and surface-trace.
Only compare newly captured left eyes. Track the same surface using the
logged world-space cameras. Changes in lighting, motion and visibility
are legitimate too. An event is a candidate to inspect, never an automatic
verdict on a material. The first two lower-resolution camera images are
for visual reference only, since a camera and an eye can see different hits.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureJitter import load_trace
from MeasureSurfaces import compare, frames, load_surfaces, project

NAMES = ('desktop', 'separated', 'opaque', 'lit', 'refraction', 'effects',
         'composed', 'graded')
EYES = NAMES[2:]


def load_passes(directory, pairs):
    path = directory / 'passes.bin'
    header = np.fromfile(path, '<u4', 4)
    if len(header) != 4:
        raise ValueError("Truncated pass header")
    magic, w, h, dropped = map(int, header)
    if magic != 0x31505647 or (w, h) != (192, 192):
        raise ValueError("Invalid pass trace")
    dtype = np.dtype([('pair', '<u4'), ('stage', '<u4'), ('seq', '<u4'),
                      ('rgb', 'u1', (h, w, 4))])
    count, rest = divmod(path.stat().st_size - 16, dtype.itemsize)
    if not 0 < count <= 4096 or rest:
        raise ValueError("Invalid pass count or truncated frame")
    records = np.memmap(path, mode='r', offset=16, dtype=dtype)
    idx, stage = records['pair'].astype(int), records['stage'].astype(int)
    if (np.any(idx >= len(pairs)) or np.any(stage >= len(NAMES)) or
            np.any(np.diff(idx * len(NAMES) + stage) <= 0) or
            not np.array_equal(records['seq'], pairs['seq'][idx])):
        raise ValueError("Pass order or scene identity mismatch")
    groups = {}
    for i, k, row in zip(idx, stage, records):
        groups.setdefault(int(i), {})[NAMES[k]] = row['rgb'][:, :, :3]
    return groups, dropped


def contributions(current, previous, data, mask):
    """Decompose signed change into increments at identical locations."""
    now, then = data[current['frame']], data[previous['frame']]
    xy, _ = project(current, previous)
    y, x = np.indices(mask.shape, dtype=np.float32)
    centres = np.dstack((x, y))*4 + (8.5/4-.5)

    def lookup(grid, coordinates, shape):
        scale = np.array(grid.shape[:2][::-1], dtype='f') / np.array(shape[::-1], dtype='f')
        uv = (coordinates+.5)*scale-.5
        return cv2.remap(grid[:, :, 1], uv, None, cv2.INTER_LINEAR,
                         borderMode=cv2.BORDER_REPLICATE).astype('f')

    steps, present = [], []
    for key in EYES:
        # An omitted refraction or effect stage passes the image through.
        # An absent first/last image is an incomplete comparison.
        if key in now:
            a = lookup(now[key], centres, current['image'].shape)
        if key in then:
            b = lookup(then[key], xy, previous['image'].shape)
        steps.append(a-b)
        present.append(int(key in now) | (2*int(key in then)))
    final = steps[-1]
    # Require corroboration on the independently reduced pass grid.
    change = mask & (abs(final) >= 20)
    increments = np.diff(np.stack(steps), axis=0, prepend=np.zeros_like(final)[None])
    leading = np.argmax(increments * np.sign(final), axis=0)
    counts = np.bincount(leading[change], minlength=len(EYES))
    return dict(present=present, hits=int(change.sum()),
                contributions=dict(zip(EYES, map(int, counts))))


def measure(directory, warmup=500):
    if not np.isfinite(warmup) or warmup < 0:
        raise ValueError('Invalid warmup')
    pairs, lens, images, skipped = load_trace(directory)
    surfaces, missing = load_surfaces(directory, pairs, images['image'].shape[1:])
    data, dropped = load_passes(directory, pairs)
    previous = None
    rows = []
    for view in frames(pairs, lens, images, surfaces, 0):
        i = view['frame']
        if i not in data:
            continue
        if not all(k in data[i] for k in ('opaque', 'lit', 'graded')):
            previous = None
            continue
        if previous is not None and pairs['ms'][previous['frame']] >= warmup:
            diff = compare(view, previous)
            valid = int(diff['valid'].sum())
            if valid >= 256:
                change = diff['common'] & (abs(diff['delta']) >= 24)
                info = contributions(view, previous, data, change)
                rows.append(dict(pair=i, prior=previous['frame'], seq=int(pairs['seq'][i]),
                                 ms=round(pairs['ms'][i]), rays=valid, **info))
        previous = view
    if not rows:
        raise ValueError('No complete overlapping stage pairs')
    totals = {name: sum(r['contributions'][name] for r in rows) for name in EYES}
    worst = sorted(rows, key=lambda r: r['hits']/r['rays'], reverse=True)
    return dict(scenes=len(data), comparisons=len(rows), skipped_images=skipped,
                skipped_surfaces=missing, skipped_passes=dropped,
                rays=sum(r['rays'] for r in rows), contributions=totals, worst=worst[:12])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--warmup', type=float, default=500)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    print(json.dumps(measure(args.directory, args.warmup), indent=2, allow_nan=False))
