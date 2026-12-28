"""Attribute large brightness changes to passes in the simulator.

Use a series folder with pass-trace, steady-images and surface-trace.
Only compare newly captured left eyes. Track the same surface using the
logged world-space cameras. Changes in lighting, motion and visibility
are legitimate too. An event is a candidate to inspect, never an automatic
verdict on a material. The first two lower-resolution camera images are
for visual reference only, since a camera and an eye can see different hits.

The by_camera breakdown uses only overlapping surfaces with a steady
unlit material. Its denominator is specific to each region. A crossing
means the *same world point* moved through a plane of the desktop camera.
No membership or match is inferred from the lighting result.

Use --apart-ms 450 (for example) to test gradual drift during a turn.
The residual is the signed change after lighting minus the change of
the underlying material. It can include genuine animated lighting.
"""
import argparse
import json
from collections import deque
from pathlib import Path

import cv2
import numpy as np

from MeasureJitter import load_trace
from MeasureStability import basis, capture_basis
from MeasureSurfaces import compare, frames, load_surfaces, project

NAMES = ('desktop', 'separated', 'opaque', 'lit', 'refraction', 'effects',
         'composed', 'graded')
EYES = NAMES[2:]
EXTRA = ('projected', 'hits', 'before_edges', 'normals', 'source_opaque')
# Extra observations come after the two original source images, before
# the native depth can be repaired. Keep the on-disk stage IDs stable.
# Normals and the optional opaque reference have the same place in
# the pipeline. Never accept both for one eye of a pair.
ORDER = (0, 1, 5, 6, 7, 8, 9, 11, 2, 3, 10, 4, 4)
REGIONS = ('cross_origin', 'behind', 'cross_edge', 'outside', 'inside')


def camera_zones(hit, slopes):
    """0 behind the projection plane, 1 outside the sides, 2 inside."""
    if not np.isfinite(slopes).all() or np.any(np.asarray(slopes) <= 0):
        raise ValueError("Invalid desktop lens")
    z = -hit[..., 2]
    outside = np.any(abs(hit[..., :2]) > z[..., None]*slopes, axis=-1)
    return np.where(z <= .01, 0, np.where(outside, 1, 2))


def camera_region(start, end):
    lo, hi = np.minimum(start, end), np.maximum(start, end)
    return np.where(lo == 0, np.where(hi == 0, 1, 0),
                    np.where(lo == 1, np.where(hi == 1, 3, 2), 4))


def partition(current, previous, cameras, axes, slopes):
    """The measured eye offset can be large, particularly in Fixed Mode."""
    def observed(i):
        delta = current['origin'] - cameras[i]
        # Add the delta before rotating to keep precision at large world coordinates.
        hit = (current['location'] + delta) @ axes[i].T
        return camera_zones(hit, slopes[i])
    return camera_region(observed(previous['frame']), observed(current['frame']))


def load_passes(directory, pairs, detail=False, windows=False, eye=0):
    stereo = (directory/'trace-stereo').is_file()
    if eye not in (0, 1) or (eye and not stereo) or (stereo and
            (not windows or not (directory/'trace-pairs').is_file())):
        raise ValueError("Unexpected eye or trace mode")
    if (directory / 'trace-windows.txt').exists() != windows:
        raise ValueError("Pass sampler layout mismatch")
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
    view, stage = np.divmod(stage, 16)
    opaque_source = (directory/'trace-opaque-source').is_file()
    if ((opaque_source and (not windows or np.any(stage == 11))) or
            (not opaque_source and np.any(stage == 12))):
        raise ValueError("Inconsistent optional source measurement")
    if (np.any(idx >= len(pairs)) or np.any(stage >= len(ORDER)) or np.any(view > int(stereo)) or
            np.any(np.diff((2*idx + view) * len(ORDER) + np.asarray(ORDER)[stage]) <= 0) or
            not np.array_equal(records['seq'], pairs['seq'][idx])):
        raise ValueError("Pass order or scene identity mismatch")
    # Older pass traces left this byte zero. Refuse to treat an absent
    # measurement as perfect temporal stability.
    if detail and not any(np.any(records[j]['rgb'][:, :, 3]) for j in np.flatnonzero(
            (view == eye) & (stage < len(NAMES)))):
        raise ValueError("This trace has no native pixel samples")
    groups = {}
    for i, k, side, row in zip(idx, stage, view, records):
        if side != eye:
            continue
        if k >= len(NAMES):
            if detail:
                groups.setdefault(int(i), {})[EXTRA[k-len(NAMES)]] = row['rgb']
            continue
        groups.setdefault(int(i), {})[NAMES[k]] = row['rgb'] if detail else row['rgb'][:, :, :3]
    return groups, dropped


def contributions(current, previous, data, mask, common=None, regions=None):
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
    result = dict(present=present, hits=int(change.sum()),
                  contributions=dict(zip(EYES, map(int, counts))))
    if regions is not None:
        stable = common & (abs(steps[0]) <= 6)
        jumps = change & stable & (leading == EYES.index('lit'))
        result['by_camera'] = {
            name: dict(stable=int(np.count_nonzero(stable & (regions == i))),
                       lit=int(np.count_nonzero(jumps & (regions == i))))
            for i, name in enumerate(REGIONS)}
        error = abs(steps[1] - steps[0])
        result['residual'] = {}
        for i, name in enumerate(REGIONS):
            values = error[stable & (regions == i)]
            result['residual'][name] = dict(total=int(values.sum()),
                                           over6=int((values >= 6).sum()),
                                           over12=int((values >= 12).sum()),
                                           over24=int((values >= 24).sum()))
    return result


def separated(views, data, ms, warmup, apart):
    """Choose by actual display time, independent of frame-rate fluctuations."""
    if not np.isfinite(apart) or apart < 0:
        raise ValueError('Invalid time separation')
    history = deque()
    for view in views:
        i = view['frame']
        if i not in data:
            continue
        if not all(k in data[i] for k in ('opaque', 'lit', 'graded')):
            history.clear()
            continue
        now = float(ms[i])
        if not np.isfinite(now) or (history and now < history[-1][0]):
            raise ValueError('Invalid pass timeline')
        if now < warmup:
            continue
        want = now - apart
        while len(history) > 1 and abs(history[1][0]-want) <= abs(history[0][0]-want):
            history.popleft()
        # Ignore implausible time gaps, including pauses for the full-res probes.
        if history and (not apart or abs(history[0][0]-want) <= max(20, apart*.12)):
            yield view, history[0][1]
        history.append((now, view))


def measure(directory, warmup=500, apart=0):
    if not np.isfinite(warmup) or warmup < 0:
        raise ValueError('Invalid warmup')
    pairs, lens, images, skipped = load_trace(directory)
    surfaces, missing = load_surfaces(directory, pairs, images['image'].shape[1:])
    axes = capture_basis(pairs, lens)
    cameras = np.column_stack([lens['cam'+c] for c in 'XYZ'])
    slopes = np.column_stack((lens['h'], lens['v']))
    if not np.isfinite(axes).all():
        raise ValueError("Invalid reference-camera direction")
    data, dropped = load_passes(directory, pairs)
    rows = []
    views = frames(pairs, lens, images, surfaces, 0)
    for view, previous in separated(views, data, pairs['ms'], warmup, apart):
        i = view['frame']
        diff = compare(view, previous)
        valid = int(diff['valid'].sum())
        if valid >= 256:
            change = diff['common'] & (abs(diff['delta']) >= 24)
            regions = partition(view, previous, cameras, axes, slopes)
            info = contributions(view, previous, data, change, diff['common'], regions)
            rows.append(dict(pair=i, prior=previous['frame'], seq=int(pairs['seq'][i]),
                             ms=round(pairs['ms'][i]), rays=valid, **info))
    if not rows:
        raise ValueError('No complete overlapping stage pairs')
    totals = {name: sum(r['contributions'][name] for r in rows) for name in EYES}
    breakdown = {name: {k: sum(r['by_camera'][name][k] for r in rows)
                        for k in ('stable', 'lit')} for name in REGIONS}
    for name in REGIONS:
        total = {k: sum(r['residual'][name][k] for r in rows)
                 for k in ('total', 'over6', 'over12', 'over24')}
        breakdown[name].update(total)
    gaps = [float(pairs['ms'][r['pair']])-float(pairs['ms'][r['prior']]) for r in rows]
    worst = sorted(rows, key=lambda r: r['hits']/r['rays'], reverse=True)
    return dict(scenes=len(data), comparisons=len(rows), skipped_images=skipped,
                skipped_surfaces=missing, skipped_passes=dropped,
                rays=sum(r['rays'] for r in rows), contributions=totals,
                apart_ms=apart, median_ms=float(np.median(gaps)),
                by_camera=breakdown, worst=worst[:12])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--warmup', type=float, default=500)
    parser.add_argument('--apart-ms', type=float, default=0,
                        help='Time between observations in ms. Zero compares consecutive scenes.')
    args = parser.parse_args()
    cv2.setNumThreads(1)
    print(json.dumps(measure(args.directory, args.warmup, args.apart_ms), indent=2, allow_nan=False))
