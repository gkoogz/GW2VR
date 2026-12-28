"""Track visible ground, foliage and shadows in a native-size stereo trace.

For simulation runs using compare-hits and trace-windows.txt. Pass the actual
eye resolution. With trace-stereo, --eye 1 selects the right eye. All samples precede the HUD. Each observation
tracks one eye ray at the *middle* pose into its neighbours using the logged
asymmetric views, translations, and that middle ray's measured depth. Changes
on different surfaces, real motion, reflection and particles need inspection.
These numbers alone cannot distinguish a defect from animation.
"""
import argparse
import collections
from functools import lru_cache
import json
from pathlib import Path

import cv2
import numpy as np

from AttributeChanges import load_passes
from MeasureExcess import decode
from MeasureJitter import frustum, load_views
from MeasureLandscape import eye_axes
from MeasureStability import basis, capture_basis

EXTENT = 96


def offsets(path, side):
    tokens = path.read_text(encoding='ascii').split()
    if (len(tokens) != 8 or any(not n.isdecimal() or int(n) > 10000 for n in tokens)
            or not EXTENT+2 <= side <= 16384):
        raise ValueError('Invalid window coordinates or eye width')
    v = np.array(tokens, dtype='f').reshape(4, 2)
    return np.clip((v*side*.0001).astype(int)-EXTENT//2, 1, side-EXTENT-1)


def transforms(pairs, lens, keys, size, offset, eye=0):
    """Return per-window ray and eye origin in world coordinates."""
    if eye not in (0, 1):
        raise ValueError('Invalid stereo eye')
    prefix = 'lr'[eye]
    q = lens[keys]
    cam = capture_basis(pairs[keys], q)
    origin = np.column_stack([q['cam'+n] for n in 'XYZ'])
    origin += np.einsum('ni,nij->nj', np.column_stack([q[prefix+n] for n in 'xyz']), cam)
    if not np.isfinite(origin).all():
        raise ValueError('Non-finite origin')
    move = np.eye(3)
    move[:2, 2] = offset
    ray = np.stack([frustum(row, eye, size, size) @ move for row in q])
    return eye_axes(pairs[keys], q, prefix).transpose(0, 2, 1) @ ray, origin


def resample(world, transform, shift, before_z, channels, pad):
    zxy = cv2.transform(world, np.column_stack((transform, transform @ shift)).astype('f'))
    z = zxy[..., 2]
    uv = zxy[..., :2]/np.maximum(.001, z[..., None])
    # The mask never crosses a window seam. Edge texels cannot acquire
    # false support from samples clamped at the boundary.
    inside = (z > .01) & np.all((uv >= pad) & (uv <= EXTENT-1-pad), axis=-1)
    seen = cv2.remap(before_z, uv, None, cv2.INTER_NEAREST)
    match = inside & (seen > 0) & (abs(z-seen) <= .005*z+.01)
    measured = cv2.remap(channels, uv, None, cv2.INTER_LINEAR)
    return measured, match, uv


def extract(row, tile, patch, diagnostic, control='nearest'):
    """Common support lets nearest and filtered game references use the same hits."""
    if control not in ('nearest', 'common', 'filtered'):
        raise ValueError("Unknown reference sampling")
    dx, dy = tile % 2 * EXTENT, tile // 2 * EXTENT
    def get(key):
        return row[key][dy:dy+EXTENT, dx:dx+EXTENT]
    z, matched, _, signs = decode(get('hits'))
    parts = [get(k)[..., 3] for k in ('opaque', 'lit', 'graded')]
    if control != 'nearest':
        # Only native windows can carry this flag. A full-eye trace
        # instead uses the low five bits as a count out of sixteen.
        matched &= (get('hits')[..., 3] & 31) == 4
    parts.append(get('projected')[..., 3 if control == 'filtered' else 0])
    if diagnostic:
        parts.extend(np.moveaxis(get('composed')[..., :3], 2, 0))
    fields = np.stack(parts, axis=2).astype('f')
    if patch > 1:
        fields = cv2.blur(fields, (patch, patch))
        matched = cv2.erode(matched.astype('u1'), np.ones((patch, patch), 'u1')) != 0
    return z, np.dstack((fields, matched, signs > 0))


def aligned_windows(pairs, lens, data, keys, adjacent, side, origin, tile, patch,
                    diagnostic=False, eye=0, control='nearest', triples=None):
    """Match each side independently. No chaining of optical flow or frame history."""
    maps, origins = transforms(pairs, lens, keys, side, origin, eye)
    inverse = np.linalg.inv(maps)
    yy, xx = np.indices((EXTENT, EXTENT), dtype='f')
    pixels = np.dstack((xx, yy))
    pad = patch//2+1
    border = (xx >= pad) & (xx < EXTENT-pad) & (yy >= pad) & (yy < EXTENT-pad)
    @lru_cache(maxsize=16)
    def sample(index):
        return extract(data[keys[index]], tile, patch, diagnostic, control)

    if triples is None:
        triples = ((i-1, i, i+1) for i in range(1, len(keys)-1) if adjacent[i-1] and adjacent[i])
    for left, j, right in triples:
        z, current = sample(j)
        valid = (z > 0) & border
        pos = cv2.transform(pixels, maps[j].astype('f'))*z[:, :, None]
        values = []
        for i in (left, right):
            val, shared, uv = resample(pos, inverse[i], origins[j]-origins[i], *sample(i), pad)
            valid &= shared
            values.append(val)
        if np.any(valid):
            yield keys[j], z, valid, (values[0], current, values[1])


def follow(pairs, lens, data, keys, adjacent, side, origin, tile, patch, diagnostic=False, eye=0):
    for key, z, valid, views in aligned_windows(
            pairs, lens, data, keys, adjacent, side, origin, tile, patch, diagnostic, eye):
        yield key, z[valid], np.stack([v[valid] for v in views])


def reversal(t):
    return np.maximum(0, np.maximum(np.minimum(t[1]-t[0], t[1]-t[2]),
                                   np.minimum(t[0]-t[1], t[2]-t[1])))


def adjacent_views(keys, sequence, times, max_ms, per_pair):
    """Require contiguous sampled pairs in display mode and fresh scene IDs otherwise."""
    jumps = np.diff(np.asarray(sequence, dtype=np.int64))
    dt = np.diff(times)
    good = (dt > 0) & (dt <= max_ms)
    if per_pair:
        return good & (np.diff(keys) == 1) & ((jumps == 0) | (jumps == 1))
    return good & (jumps == 1)


def intervals(keys, sequence, adjacent):
    # Keep the order of updates. A-B-A flashes in a single world can be
    # diagnosed independently of A-B-A flashes spanning a change of world.
    names = {}
    for i in np.flatnonzero(adjacent[1:] & adjacent[:-1])+1:
        left = 'new' if sequence[i] != sequence[i-1] else 'repeat'
        right = 'new' if sequence[i+1] != sequence[i] else 'repeat'
        names[keys[i]] = left+'_'+right
    return names


def inputs(directory, start, end, side, max_ms, eye=0):
    if not (0 <= start < end and 0 < max_ms <= 500):
        raise ValueError('Invalid sampling times')
    right = directory/'trace-windows-right.txt'
    windows = offsets(right if eye and right.is_file() else directory/'trace-windows.txt', side)
    pairs, lens = load_views(directory)
    data, dropped = load_passes(directory, pairs, detail=True, windows=True, eye=eye)
    required = {'hits', 'graded', 'lit', 'opaque', 'projected'}
    keys = np.array([k for k, v in data.items() if start < pairs['ms'][k] < end and required <= v.keys()], dtype=int)
    adjacent = adjacent_views(keys, pairs['seq'][keys], pairs['ms'][keys], max_ms,
                              (directory/'trace-pairs').is_file())
    if len(keys) < 3 or not np.any(adjacent[1:] & adjacent[:-1]):
        raise ValueError('No triples of adjacent scenes')
    return windows, pairs, lens, data, dropped, keys, adjacent


def measure(directory, side, patch=5, start=3500, end=21200, max_ms=110, eye=0):
    if patch not in (1, 3, 5, 9):
        raise ValueError('Use a 1, 3, 5 or 9 pixel footprint')
    windows, pairs, lens, data, dropped, keys, adjacent = inputs(directory, start, end, side, max_ms, eye)
    per_pair = (directory/'trace-pairs').is_file()
    cadence = intervals(keys, pairs['seq'][keys], adjacent) if per_pair else {}
    result = []
    for tile, origin in enumerate(windows):
        groups = collections.defaultdict(collections.Counter)
        for key, z, vals in follow(pairs, lens, data, keys, adjacent, side, origin, tile, patch, eye=eye):
            raw, lit, final, game = reversal(vals[..., :4]).T
            stable = np.ptp(vals[..., 0], axis=0) <= 3
            matched = np.all(vals[..., -2] >= .9999, axis=0)
            edge = np.any(vals[..., -1] > .001, axis=0)
            masks = [('all', z > 0), ('matched', matched), ('thin_or_edge', edge),
                     ('steady', stable), ('steady_unpaired', stable & ~matched)]
            if per_pair:
                masks.extend([(cadence[key], z > 0), (cadence[key]+'_matched', matched)])
            for name, mask in masks:
                n = int(mask.sum())
                if not n:
                    continue
                g = groups[name]
                g.update(count=n, groups=1)
                for what, t in [('raw', raw), ('lit', lit), ('eye', final), ('original', game)]:
                    if what == 'original' and not name.endswith('matched'):
                        continue
                    for level in (5, 12, 28):
                        g[what+str(level)] += int(np.count_nonzero(mask & (t > level)))
        # A sky-only window has no finite receiver to compare.
        # Keep its index and make the omission explicit. Never count it
        # as a static observation, or lose measurements from other tiles.
        result.append(dict(index=tile, origin=origin.tolist(), groups=groups,
                           observed=bool(groups)))
    if not any(r['observed'] for r in result):
        raise ValueError('No shared surfaces in any of the windows')
    return dict(**({'left_eye': side} if not eye else {'right_eye': side}), patch=patch, scenes=len(np.unique(pairs['seq'][keys])),
                samples=len(keys), cadence='pairs' if per_pair else 'scenes',
                intervals=dict(collections.Counter(cadence.values())), dropped=int(dropped),
                triples=int(np.count_nonzero(adjacent[1:] & adjacent[:-1])), windows=result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--side', type=int, required=True)
    parser.add_argument('--patch', type=int, default=5)
    parser.add_argument('--eye', type=int, choices=(0, 1), default=0)
    parser.add_argument('--start', type=float, default=3500)
    parser.add_argument('--end', type=float, default=21200)
    parser.add_argument('--max-ms', type=float, default=110)
    cv2.setNumThreads(1)
    print(json.dumps(measure(**vars(parser.parse_args())), indent=2, allow_nan=False))
