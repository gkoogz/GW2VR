"""Isolate light changes on consecutive presentations of a single GW2 scene.

Read a bounded frame-audit native-window trace (trace-pairs, compare-hits,
incident-inputs, pass-trace) with light-steps.tsv. Use --direct for the
shade-every control. Count a cache lookup even if it rejected a pixel. The
full shader owns those misses and must still have its original inputs.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from MeasureExcess import decode
from MeasureWindowMotion import EXTENT, inputs, transforms


def transitions(steps, pairs, keys, adjacent, eye, control):
    """An earlier scene, skipped picture or later read cannot stand in for the first read."""
    if (steps.ndim != 2 or steps.shape[1] != 4 or len(steps) > 4096
            or not np.issubdtype(steps.dtype, np.integer)
            or np.any(steps < 0) or np.any(steps[:, 1] > 1) or np.any(steps[:, 3] > 2)
            or np.any(steps[:, 0] >= len(pairs)) or eye not in (0, 1)):
        raise ValueError("Invalid lighting steps")
    row, _, sequence, action = steps[steps[:, 1] == eye].T
    if (np.any(np.diff(row) <= 0) or not np.array_equal(sequence, pairs['seq'][row])
            or not np.all(np.isin(keys, row))):
        raise ValueError("Mismatched presentation or scene")
    left, right = keys[:-1], keys[1:]
    same = (pairs['seq'][left] == pairs['seq'][right]) & (right == left+1) & adjacent
    mode = action[np.searchsorted(row, keys)]
    if control:
        # First two direct presentations, not all combinations of repeats.
        start = np.r_[True, np.diff(pairs['seq']) != 0]
        which = same & start[left] & (mode[:-1] == 0) & (mode[1:] == 0)
    else:
        which = same & (mode[:-1] == 1) & (mode[1:] == 2)
    if not np.any(which):
        raise ValueError("No eligible fresh-to-repeat transitions")
    return np.flatnonzero(which)


def measure(directory, side, eye, control=False):
    if not (directory/'trace-pairs').is_file() or not (directory/'complete').is_file():
        raise ValueError("Need a complete trace with every pair sampled")
    steps = directory/'light-steps.tsv'
    if not 0 < steps.stat().st_size < 512*1024:
        raise ValueError("Invalid step length")
    with steps.open(encoding='ascii') as stream:
        if stream.readline().split() != ['pair', 'eye', 'seq', 'action']:
            raise ValueError("Unexpected step fields")
        steps = np.loadtxt(stream, dtype=np.int64, ndmin=2)
    windows, pairs, lens, data, dropped, keys, adjacent = inputs(directory, 3000, 23000, side, 125, eye)
    if dropped:
        raise ValueError("Trace overflow")
    index = transitions(steps, pairs, keys, adjacent, eye, control)
    rays, origins = transforms(pairs, lens, keys, side, (0, 0), eye)
    still = np.all(rays[index] == rays[index+1], axis=(1, 2)) & np.all(
        origins[index] == origins[index+1], axis=1)
    # Signed area differences can detect a synchronized pulse even under
    # small head movement. A single pixel's difference is only diagnostic
    # at an identical pose and unchanged geometry, material and reference.
    result = []
    for i, (x, y) in enumerate(windows):
        row, col = divmod(i, 2)
        tile = np.s_[row*EXTENT:(row+1)*EXTENT, col*EXTENT:(col+1)*EXTENT]
        totals = {k: [] for k in ('raw', 'lit', 'display')}
        eligible = jumps = 0
        for j, fixed in zip(index, still):
            a, b = data[keys[j]], data[keys[j+1]]
            for key, stage in zip(totals, ('opaque', 'lit', 'graded')):
                delta = a[stage][tile][..., 3].astype(np.int16) - b[stage][tile][..., 3]
                totals[key].append(float(delta.mean()))
            if not fixed:
                continue
            z = decode(a['hits'][tile])[0]
            support = (z > 0) & (z == decode(b['hits'][tile])[0])
            for stage in ('opaque', 'projected', 'hits'):
                support &= np.all(a[stage][tile] == b[stage][tile], axis=2)
            lit = a['lit'][tile][..., 3].astype(np.int16) - b['lit'][tile][..., 3]
            eligible += int(support.sum())
            jumps += int((support & (np.abs(lit) > 20)).sum())
        result.append(dict(tile=i, origin=[int(x), int(y)], unchanged=eligible,
                           jumps_over_20=jumps if eligible else None,
                           mean_first_minus_repeat={k: round(float(np.mean(v)), 5) for k, v in totals.items()}))
    return dict(eye=eye, control=control, transitions=len(index), fixed=int(still.sum()), regions=result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--side', required=True, type=int, help='actual eye width in pixels')
    parser.add_argument('--eye', type=int, choices=(0, 1), default=0)
    parser.add_argument('--direct', action='store_true')
    args = parser.parse_args()
    print(json.dumps(measure(args.directory, args.side, args.eye, args.direct), indent=2, allow_nan=False))
