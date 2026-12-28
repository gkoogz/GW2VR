"""How big was the flash? Localise brief lighting faults in a stereo trace.

A large contiguous flash can be more distracting than many isolated pixels.
Measure the largest connected brightening or darkening on the same surface
across three views. Also count mild variation without a brightness threshold.
Keep comparisons on *exactly the same* samples as the projected GW2 control.
A quiet raw material is a filter for investigation, not proof of no animation.
Requires compare-hits, trace-windows.txt and the original eye resolution.
Nearest uses every matched centre. Common restricts that reference to fully
visible 2x2 footprints. Filtered uses display-space interpolation on the
exact same support as common. Both require four-sample window traces.
With --light-only compare the lit eye against GW2 before transparent
effects and display grading instead. This needs trace-opaque-source, which
uses the optional normals slot. Missing source observations break the trace.
Recorded checks every adjacent triple. Scenes takes the first pair of
each fresh world so that repeats cannot conceal a multi-frame flash.
Time checks a fixed lag in milliseconds, within 25% on either side.
"""
import argparse
from collections import Counter
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureWindowMotion import aligned_windows, inputs


def sample_triples(sequence, times, adjacent, max_ms=80, cadence='recorded', lag_ms=None):
    """Return indices, not display IDs. Never bridge a hole in a recording."""
    t = np.asarray(times, dtype=np.float64)
    seq = np.asarray(sequence, dtype=np.int64)
    ok = np.asarray(adjacent, dtype=bool)
    if (t.ndim != 1 or seq.shape != t.shape or len(t) < 3 or ok.shape != (len(t)-1,)
            or not np.isfinite(t).all() or not 0 < max_ms <= 500):
        raise ValueError("Invalid cadence data")
    if cadence not in ('recorded', 'scenes', 'time'):
        raise ValueError("Expected recorded, scenes or time")
    if cadence != 'time' and lag_ms is not None:
        raise ValueError("Use --cadence time with --lag-ms")
    dt = np.diff(t)
    breaks = np.r_[0, np.cumsum(~ok | (dt <= 0) | (dt > max_ms))]
    if cadence == 'time':
        if lag_ms is None or not 0 < lag_ms <= max_ms or np.any(dt <= 0):
            raise ValueError("Choose a positive lag within --max-ms and use increasing times")
        # Closest actual views to t +/- lag. No cross-fades or interpolated poses.
        # Reject endpoints more than 25% off rather than quietly mixing time scales.
        def nearest(target):
            right = np.minimum(len(t)-1, np.searchsorted(t, target))
            left = np.maximum(0, right-1)
            return np.where(np.abs(t[right]-target) < np.abs(t[left]-target), right, left)
        centre = np.arange(len(t))
        earlier, later = nearest(t-lag_ms), nearest(t+lag_ms)
        tolerance = lag_ms*.25
        chosen = ((np.abs(t-t[earlier]-lag_ms) <= tolerance) &
                  (np.abs(t[later]-t-lag_ms) <= tolerance))
    else:
        indices = np.arange(len(t))
        if cadence == 'scenes':
            indices = indices[np.r_[True, np.diff(seq) != 0]]
        earlier, centre, later = indices[:-2], indices[1:-1], indices[2:]
        chosen = np.ones(len(centre), bool)
        if cadence == 'scenes':
            chosen &= ((seq[centre]-seq[earlier] == 1) & (seq[later]-seq[centre] == 1))
    chosen &= ((breaks[earlier] == breaks[later]) & (t[centre]-t[earlier] <= max_ms) &
               (t[later]-t[centre] <= max_ms))
    if not np.any(chosen):
        raise ValueError("No complete triples at requested cadence")
    return np.column_stack((earlier, centre, later))[chosen]


def pulse(a, b, c):
    """Positive for bright singles, negative for dark, zero for ramps."""
    rise = b-a
    fall = b-c
    return np.maximum(0, np.minimum(rise, fall)) + np.minimum(0, np.maximum(rise, fall))


def candidates(valid, views, quiet):
    a, b, c = views
    signals = pulse(a[:, :, :4], b[:, :, :4], c[:, :, :4])
    measured = np.minimum(np.minimum(a[:, :, -2], b[:, :, -2]), c[:, :, -2]) >= .9999
    raw = [v[:, :, 0] for v in views]
    still = np.maximum.reduce(raw) - np.minimum.reduce(raw) <= quiet
    return signals, {'visible': valid, 'paired': valid & measured,
                     'paired_steady': valid & measured & still, 'unpaired_steady': valid & ~measured & still}


def largest(values, mask, threshold, size=0):
    """Find one-polarity 8-neighbour components. Never join over a gap."""
    result = None
    for sign in (1, -1):
        highlight = mask & (sign*values > threshold)
        if np.count_nonzero(highlight) <= size:
            continue
        n, _, stats, _ = cv2.connectedComponentsWithStats(highlight.astype(np.uint8), connectivity=8)
        if n < 2:
            continue
        index = 1+np.argmax(stats[1:, cv2.CC_STAT_AREA])
        x, y, w, h, area = map(int, stats[index])
        if area > size:
            size = area
            result = dict(area=area, sign=sign, box=[x, y, w, h])
    return result


def summarise(rows, threshold=8, quiet=3, *, allow_empty=False):
    if threshold <= 0 or quiet < 0:
        raise ValueError("Invalid brightness limits")
    summaries = {}
    for key, _, valid, views in rows:
        signals, groups = candidates(valid, views, quiet)
        for name, mask in groups.items():
            count = int(mask.sum())
            if not count:
                continue
            row = summaries.setdefault(name, dict(totals=Counter(), largest={}))
            totals = row['totals']
            totals.update(pixels=count, triples=1)
            # GW2 brightness is undefined for unpaired hits. The same rule
            # applies to the union of paired and unpaired points.
            paired = name in ('paired', 'paired_steady')
            for j, channel in enumerate(('raw', 'lit', 'eye', 'game')):
                if channel == 'game' and not paired:
                    continue
                signal = signals[:, :, j]
                observed = signal[mask].astype(np.float64)
                totals[channel+'_abs'] += float(np.abs(observed).sum())
                totals[channel+'_above'] += int(np.count_nonzero(np.abs(observed) > threshold))
                if channel not in ('eye', 'game'):
                    continue
                prev = row['largest'].get(channel, {}).get('area', 0)
                peak = largest(signal, mask, threshold, prev)
                if peak:
                    row['largest'][channel] = dict(pair=int(key), **peak)
            if paired:
                game = [v[:, :, 3] for v in views]
                check = np.maximum.reduce(game) - np.minimum.reduce(game) <= quiet
                isolated = mask & check
                totals['quiet_game'] += int(np.count_nonzero(isolated))
                totals['eye_over_quiet_game'] += int(np.count_nonzero(
                    isolated & (np.abs(signals[:, :, 2]) > threshold)))
                prev = row['largest'].get('eye_over_quiet_game', {}).get('area', 0)
                peak = largest(signals[:, :, 2], isolated, threshold, prev)
                if peak:
                    row['largest']['eye_over_quiet_game'] = dict(pair=int(key), **peak)
    if not summaries and not allow_empty:
        raise ValueError("No shared consecutive views in this window")
    for group in summaries.values():
        t = group['totals']
        group['per_pixel'] = {k: v/t['pixels'] for k, v in t.items() if k not in ('pixels', 'triples')}
    return summaries


def before_effects(data, keys, adjacent):
    """Use the game's actual input to the effect pass for the same eye hit."""
    seen = np.array(['source_opaque' in data[k] for k in keys], dtype=bool)
    if not np.any(seen):
        raise ValueError("No opaque source in this trace")
    # Retain all indices so a missing measurement cannot bridge a gap.
    rows = {k: dict(data[k], graded=data[k]['lit'], projected=data[k]['source_opaque'])
            for k in keys[seen]}
    return rows, adjacent & seen[:-1] & seen[1:]


def measure(directory, side, patch=3, eye=0, start=3200, end=12800, max_ms=80, threshold=8, quiet=3,
            control='nearest', cadence='recorded', lag_ms=None, light_only=False):
    if patch not in (1, 3, 5, 9):
        raise ValueError("Use an odd footprint of 1, 3, 5 or 9")
    boxes, pairs, lens, data, drop, keys, adjacent = inputs(directory, start, end, side, max_ms, eye)
    if control != 'nearest' and not any(np.any((data[k]['hits'][:, :, 3] & 31) == 4) for k in keys):
        raise ValueError('No four-tap observations in this trace')
    if light_only:
        data, adjacent = before_effects(data, keys, adjacent)
    times = pairs['ms'][keys]
    seq = pairs['seq'][keys]
    steps = sample_triples(seq, times, adjacent, max_ms, cadence, lag_ms)
    windows = []
    for tile, origin in enumerate(boxes):
        rows = aligned_windows(pairs, lens, data, keys, adjacent, side, origin, tile, patch, eye=eye, control=control,
                               triples=steps)
        groups = summarise(rows, threshold, quiet, allow_empty=True)
        windows.append(dict(index=tile, origin=origin.tolist(), groups=groups, observed=bool(groups)))
    if not any(w['observed'] for w in windows):
        raise ValueError("No shared consecutive views in any window")
    delta = np.diff(times[steps].astype(np.float64), axis=1)
    return dict(eye=eye, side=side, samples=len(keys), observed_samples=len(data) if light_only else len(keys),
                reference='opaque' if light_only else 'finished', dropped=int(drop), threshold=threshold,
                cadence=cadence, lag_ms=lag_ms, triples=len(steps), scenes=len(np.unique(seq)),
                interval_ms=dict(min=float(delta.min()), median=float(np.median(delta)), max=float(delta.max())),
                quiet=quiet, patch=patch, control=control, windows=windows)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory', type=Path)
    p.add_argument('--side', required=True, type=int)
    p.add_argument('--eye', choices=(0, 1), type=int, default=0)
    p.add_argument('--patch', type=int, default=3)
    p.add_argument('--start', type=float, default=3200)
    p.add_argument('--end', type=float, default=12800)
    p.add_argument('--max-ms', type=float, default=80)
    p.add_argument('--control', choices=('nearest', 'common', 'filtered'), default='nearest')
    p.add_argument('--cadence', choices=('recorded', 'scenes', 'time'), default='recorded')
    p.add_argument('--lag-ms', type=float)
    p.add_argument('--light-only', action='store_true')
    p.add_argument('--threshold', type=float, default=8)
    p.add_argument('--quiet', type=float, default=3)
    cv2.setNumThreads(1)
    print(json.dumps(measure(**vars(p.parse_args())), allow_nan=False, indent=2))
