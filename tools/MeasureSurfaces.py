"""Measure temporal stability using the surfaces actually hit by consecutive eyes.

Run with a frame-audit series folder containing steady.bin and surface.bin.
This is a screen for potential defects, not a count of broken frames. Moving
characters, changing illumination, mirror reflections and particles can make
valid changes. The trace uses a single colour channel and sparse depth samples.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureJitter import frustum, load_trace
from MeasureLandscape import eye_axes
from MeasureStability import basis, capture_basis


def load_surfaces(directory, pairs, shape):
    path = directory / "surface.bin"
    header = np.fromfile(path, '<u4', 4)
    if len(header) != 4:
        raise ValueError("Truncated surface header")
    magic, w, h, dropped = map(int, header)
    if magic != 0x31534647 or (h, w) != tuple(d//4 for d in shape) or min(w, h) < 2:
        raise ValueError("Incorrect surface dimensions or format")
    dtype = np.dtype([('pair', '<u4'), ('eye', '<u4'), ('seq', '<u4'),
                      ('meters', '<f4', (h, w))])
    if path.stat().st_size <= 16 or (path.stat().st_size-16) % dtype.itemsize:
        raise ValueError("Truncated surface frame")
    stream = np.memmap(path, mode='r', offset=16, dtype=dtype)
    if (np.any(stream['eye'] > 1) or np.any(stream['pair'] >= len(pairs)) or
            not np.array_equal(stream['seq'], pairs['seq'][stream['pair']])):
        raise ValueError("Surface and camera logs disagree")
    return stream, dropped


def frames(pairs, lens, images, surfaces, eye):
    h, w = images['image'].shape[1:]
    side = 'lr'[eye]
    axes = eye_axes(pairs, lens, side)
    origins = np.column_stack([lens['cam'+c] for c in 'XYZ'])
    local = np.column_stack([lens[side+c] for c in 'xyz'])
    origins += np.einsum('ni,nij->nj', local, capture_basis(pairs, lens))
    if not np.isfinite(origins).all():
        raise ValueError('Invalid eye origin')
    sel = np.flatnonzero(surfaces['eye'] == eye)
    ids = surfaces['pair'][sel].astype(int)
    if np.any(np.diff(ids) <= 0):
        raise ValueError('Out of order depth samples')
    lookup = dict(zip(ids, sel))
    # The colour mip is 4x smaller than the submitted image. Ray centres
    # are pixel 8 of each sixteen in the original, not pixel 2 of four.
    y, x = np.indices(surfaces['meters'].shape[1:], dtype='f')*4 + (8.5/4-.5)
    for image in images:
        n = int(image['pair'])
        if image['eye'] != eye or n not in lookup:
            continue
        z = surfaces['meters'][lookup[n]]
        if not np.isfinite(z).all():
            raise ValueError("Non-finite hit distance")
        # Convert signed axial depths into positions relative to the eye.
        ray = axes[n].T @ frustum(lens[n], eye, w, h)
        coords = cv2.transform(np.dstack((x, y)), ray.astype('f'))
        point = coords * np.abs(z)[:, :, None]
        ref = cv2.blur(image['image'], (5, 5))
        yield dict(frame=n, origin=origins[n], screen=np.linalg.inv(ray),
                   depth=z, location=point, image=ref,
                   centre=cv2.remap(ref, x, y, cv2.INTER_LINEAR))


def project(frame, previous):
    """Project each visible hit, including eye translation, into the other view."""
    # A projected point is affine in the current camera coordinates. Compute
    # translation at full precision before conversion to float pixel space.
    relative = frame['origin']-previous['origin']
    matrix = previous['screen']
    uvz = cv2.transform(frame['location'], np.column_stack((matrix, matrix @ relative)).astype('f'))
    projected = uvz[:, :, 2]
    xy = uvz[:, :, :2]/np.maximum(.01, uvz[:, :, 2:])
    return xy, projected


def compare(frame, previous):
    xy, projected = project(frame, previous)
    location = (xy - (8.5/4-.5)) * .25
    x, y = location.transpose(2, 0, 1)
    h, w = frame['depth'].shape
    hit = frame['depth'] != 0
    valid = (hit & (projected > .03) & (x >= 1) & (y >= 1) & (x < w-2) & (y < h-2))
    # Require agreement over the footprint. Reject uncertain silhouettes
    # instead of labelling parallax across a tree trunk as terrain flicker.
    old = previous['depth']
    d = np.abs(old)
    z = np.abs(frame['depth'])
    error = projected*.035+.05
    lo = cv2.remap(cv2.erode(d, None), location, None, cv2.INTER_NEAREST)
    hi = cv2.remap(cv2.dilate(d, None), location, None, cv2.INTER_NEAREST)
    same = valid & (hi <= projected+error) & (lo >= projected-error)
    empty = valid & (hi == 0)
    gap = valid & ((lo > projected*1.2+1) | (hi < projected*.8-1))
    # Give water its own category. These are early refractive surfaces,
    # so the same measurement also includes glass on maps that use it.
    wet = frame['depth'] < 0
    liquid = cv2.remap((old < 0).astype('f'), location, None, cv2.INTER_LINEAR)
    dry = (liquid == 0) & ~wet
    fluid = (liquid == 1) & wet
    before = cv2.remap(previous['image'], xy, None, cv2.INTER_LINEAR)
    difference = frame['centre'].astype(np.int16)-before
    abrupt = np.abs(difference) >= 24
    # Every event below has the same denominator, the count of visible
    # rays that project into the adjacent frame. They can overlap.
    return dict(valid=valid, common=same, missing=empty, depth_step=gap, wet=valid & wet,
                new_water=valid & wet & (liquid == 0), specular=same & fluid & abrupt,
                opaque=same & dry & abrupt, distant=same & dry & abrupt & (z > 45),
                delta=difference)


def overview(events, elapsed):
    result = {}
    for name in ('missing', 'depth_step', 'wet', 'new_water', 'specular', 'opaque', 'distant'):
        counts = np.array([e[name] for e in events])
        pixels = np.array([e['valid'] for e in events])
        fraction = counts/pixels
        worst = np.argsort(-fraction)
        chosen = []
        for pos in worst:
            tick = int(events[pos]['pair'])
            if not counts[pos]:
                break
            if all(abs(elapsed[tick]-v['ms']) > 350 for v in chosen):
                chosen.append(dict(pair=tick, ms=round(elapsed[tick]), fraction=float(fraction[pos])))
            if len(chosen) == 3:
                break
        result[name] = dict(fraction=float(counts.sum()/pixels.sum()), worst=chosen)
    return result


def inspect(pairs, lens, images, surfaces, eye, warmup):
    results = []
    prev = None
    for view in frames(pairs, lens, images, surfaces, eye):
        n = view['frame']
        if prev is not None and prev['frame'] == n-1 and pairs['ms'][n-1] >= warmup:
            diff = compare(view, prev)
            if np.count_nonzero(diff['valid']) >= 256:
                record = {k: np.count_nonzero(v) for k, v in diff.items() if k != 'delta'}
                results.append(dict(pair=n, **record))
        prev = view
    if not results:
        raise ValueError("Not enough overlapping hits")
    return dict(comparisons=len(results), events=overview(results, pairs['ms']))


def measure(directory, warmup=500):
    if not np.isfinite(warmup) or warmup < 0:
        raise ValueError('Invalid warmup')
    pairs, lens, images, dropped = load_trace(directory)
    surfaces, missed = load_surfaces(directory, pairs, images['image'].shape[1:])
    return dict(frames=len(pairs), skipped_images=dropped, skipped_surfaces=missed,
                **{k: inspect(pairs, lens, images, surfaces, i, warmup)
                   for i, k in enumerate(('left', 'right'))})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--warmup', type=float, default=500)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    print(json.dumps(measure(args.directory, args.warmup), indent=2, allow_nan=False))
