"""Compare rapid reversals in a resting eye and the matching GW2 surfaces.

The simulator's compare-hits stage stores one desktop observation for each
native eye hit, including the fraction of a larger footprint with support.
No equal-screen-coordinate assumption. A high count is a lead, not proof
of an error. In particular, compare the two lenses only in matched rows.
"""
import argparse
from collections import defaultdict
import json
from pathlib import Path

import numpy as np

from AttributeChanges import load_passes
from MeasureFlicker import same_view
from MeasureJitter import frustum, load_trace


RANGES = (4, 12, 20, 48, 110, 400)


def decode(hits):
    """Decode alignment evidence without silently accepting an absent stage."""
    packed = np.asarray(hits)
    if packed.dtype != np.uint8 or packed.ndim < 2 or packed.shape[-1] != 4:
        raise ValueError("Bad hit layout")
    word = np.ascontiguousarray(packed[..., :2])
    z = word.view('<f2')[..., 0].astype(np.float32)
    code = packed[..., 3]
    support = code & 31
    if not np.isfinite(z).all() or np.any(z < 0) or np.any(support > 16):
        raise ValueError("Invalid depth or sample count")
    return z, (packed[..., 2] <= 20) & (z > 0), support == 16, code >> 5


def reversals(values):
    """Amplitude shared by two changes in opposite directions, in code values."""
    d = np.diff(values.astype(np.int16), axis=0)
    return np.where((d[1:] < 0) != (d[:-1] < 0),
                    np.minimum(abs(d[:-1]), abs(d[1:])), 0)


def three(x):
    return x[:-2] & x[1:-1] & x[2:]


def span(x):
    return np.maximum(np.maximum(x[:-2], x[1:-1]), x[2:]) - np.minimum(
        np.minimum(x[:-2], x[1:-1]), x[2:])


def count_chunk(rows, adjacent, totals):
    """Keep the working set bounded. Adjacent is defined per interval."""
    def data(key, channel):
        return np.stack([r[key][..., channel] for r in rows])
    depth, visible, full, signs = decode(data('hits', slice(None)))
    valid = (adjacent[:-1] & adjacent[1:])[:, None, None] & three(depth > 0)
    z = depth[1:-1]
    fixed = (span(depth) <= np.maximum(.005, z*.001)) & (span(data('opaque', 3)) <= 1)
    edge = ~three(signs == 0)
    thin = ~three((signs & 4) == 0)
    for mode, ref, channel, limit, direct in (
            ('pixel', 0, 3, 12, three(visible)),
            ('patch', 3, 1, 5, three(full))):
        raw, lit, shown = [reversals(data(stage, channel)) for stage in ('opaque', 'lit', 'graded')]
        game = reversals(data('projected', ref))
        # Every comparison in a matched row has three real game samples.
        # The unpaired rows describe the eye only. The viewer can see
        # features hidden from the desktop and even outside its lens.
        events = [raw > limit, lit > limit, shown > limit, shown > 28,
                  game > limit, game > 28, shown > game+limit,
                  (shown > limit) & (game <= 2)]
        for lo, hi in zip(RANGES, RANGES[1:]):
            section = valid & (z >= lo) & (z < hi)
            for label, use in [('matched', direct), ('interior', direct & ~edge),
                               ('edge', direct & edge), ('thin', direct & thin),
                               ('fixed', direct & fixed), ('unpaired', ~direct)]:
                mask = section & use
                n = np.count_nonzero(mask)
                if not n:
                    continue
                line = totals[(mode, lo, hi, label)]
                line[0] += n
                for i, event in enumerate(events if label != 'unpaired' else events[:4]):
                    line[i+1] += np.count_nonzero(mask & event)


def analyse(rows, adjacent, chunk=16):
    if len(rows) < 3 or len(adjacent) != len(rows)-1 or not np.any(adjacent[:-1] & adjacent[1:]):
        raise ValueError("No complete three-scene intervals")
    if chunk < 1:
        raise ValueError("Invalid chunk size")
    totals = defaultdict(lambda: np.zeros(9, np.int64))
    for k in range(0, len(rows)-2, chunk):
        count_chunk(rows[k:k+chunk+2], adjacent[k:k+chunk+1], totals)
    names = ('samples', 'opaque', 'lit', 'shown', 'shown28', 'game', 'game28', 'excess', 'quiet_game')
    result = []
    for (mode, lo, hi, kind), counters in sorted(totals.items()):
        labels = names[:5] if kind == 'unpaired' else names
        result.append(dict(mode=mode, near=lo, far=hi, kind=kind,
                           **dict(zip(labels, map(int, counters)))))
    if not any(r['kind'] == 'matched' for r in result):
        raise ValueError("No matched observations")
    return result


def measure(directory, start=3500, end=21200, min_ms=25, max_ms=110):
    if not (0 <= start < end and 0 <= min_ms < max_ms):
        raise ValueError("Invalid measurement interval")
    pairs, lens, _, _ = load_trace(directory)
    by_pair, dropped = load_passes(directory, pairs, detail=True)
    needed = {'opaque', 'lit', 'graded', 'projected', 'hits'}
    ids = np.array([i for i, row in by_pair.items()
                    if start < pairs['ms'][i] < end and needed.issubset(row)], dtype=int)
    if len(ids) < 3:
        raise ValueError("Need at least three complete scenes recorded with compare-hits")
    same_view(pairs, lens, ids)
    frustum(lens[ids[0]], 0, 1, 1)
    dt = np.diff(pairs['ms'][ids])
    adjacent = (dt > min_ms) & (dt < max_ms) & (np.diff(pairs['seq'][ids]) == 1)
    result = analyse([by_pair[i] for i in ids], adjacent)
    return dict(eye='left', scenes=len(ids), missed_passes=int(dropped),
                triples=int(np.sum(adjacent[1:] & adjacent[:-1])),
                median_ms=float(np.median(dt[adjacent])), min_ms=min_ms, max_ms=max_ms,
                thresholds=dict(pixel=12, patch=5, strong=28), measurements=result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--start', type=float, default=3500)
    parser.add_argument('--end', type=float, default=21200)
    parser.add_argument('--min-ms', type=float, default=25)
    parser.add_argument('--max-ms', type=float, default=110)
    print(json.dumps(measure(**vars(parser.parse_args())), indent=2, allow_nan=False))
