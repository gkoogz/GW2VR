"""Summarize completed simulator pairs and sampled GPU pass times, in ms.

Passes are delimited by GPU timestamps in the VR device's command stream.
They include scheduling gaps. Component medians need not add up to the median
total. Pair intervals come from all submissions, independently of GPU samples.
"""

import argparse
import json
import math
from collections import defaultdict
from pathlib import Path


# EyeTiming::mark(0..18) and passMark(0..21), ordered by issue time.
# Repeated labels sum intervals from both eyes. If an
# optional pass is absent the next measured pass starts at the last mark.
MARKS = (
    (0, None), (1, 'prepare'), (2, 'locate'), (3, 'enter_eye'),
    (19, 'reference'), (20, 'directional'), (21, 'gain'), (22, 'planes'),
    (23, 'archive'), (24, 'lighting_setup'), (4, 'mirror_guide'),
    (5, 'geometry'), (25, 'sky_dome'), (6, 'coverage'), (26, 'sky_bands'),
    (7, 'lighting'), (27, 'refraction_inputs'), (28, 'reflection'),
    (29, 'transmission'), (8, 'effects'), (30, 'overlay_inputs'),
    (31, 'overlays'), (32, 'grade'), (9, 'cursor_and_end'),
    (10, 'enter_eye'), (11, 'mirror_guide'), (12, 'geometry'),
    (33, 'sky_dome'), (13, 'coverage'), (34, 'sky_bands'), (14, 'lighting'),
    (35, 'refraction_inputs'), (36, 'reflection'), (37, 'transmission'),
    (15, 'effects'), (38, 'overlay_inputs'), (39, 'overlays'), (40, 'grade'),
    (16, 'cursor_and_end'), (17, 'check'), (18, 'tail'),
)


def stats(values):
    if not values:
        return {}
    s = sorted(values)

    def percentile(p):
        pos = (len(s)-1) * p
        a, b = math.floor(pos), math.ceil(pos)
        return round(s[a] + (s[b]-s[a]) * (pos-a), 4)
    return dict(n=len(s), p50=percentile(.5), p95=percentile(.95),
                p99=percentile(.99), worst=percentile(1))


def passes(times):
    if len(times) != len(MARKS) or times[0] != 0:
        return None
    elapsed = defaultdict(float)
    previous = 0
    for i, name in MARKS[1:]:
        current = times[i]
        if current == -1 and i >= 19:
            continue
        if not math.isfinite(current) or current < previous:
            return None
        elapsed[name] += current - previous
        previous = current
    if not previous:
        return None
    elapsed['total'] = previous
    return elapsed


def analyze(folder, start=1200):
    if not math.isfinite(start) or start < 0:
        raise ValueError('Invalid warmup')
    with (folder / 'series/01/pairs.tsv').open() as f:
        keys = next(f).split()
        pairs = [dict(zip(keys, row.split(), strict=True)) for row in f if row.strip()]
    pairs = [(float(r['ms']), int(r['tick']), int(r['sceneAge'])) for r in pairs]
    if any(not math.isfinite(ms) for ms, _, _ in pairs):
        raise ValueError('Invalid pair time')
    if any(b[0] <= a[0] or b[1] < a[1] for a, b in zip(pairs, pairs[1:])):
        raise ValueError('Pair times out of order')
    pairs = [r for r in pairs if r[0] >= start]
    if len(pairs) < 2:
        raise ValueError('Need two submitted pairs after warmup')
    gaps = [b[0] - a[0] for a, b in zip(pairs, pairs[1:])]
    output = dict(pairs=len(pairs), pairs_per_second=round(1000*len(gaps)/sum(gaps), 2),
                  warmup_ms=start, interval_ms=stats(gaps),
                  scene_age_ms=stats([age for _, _, age in pairs]), incomplete=0)
    groups = defaultdict(lambda: defaultdict(list))
    with (folder / 'passes.tsv').open() as f:
        for row in f:
            if not row.strip():
                continue
            tick, _, changes, *stamps = row.split()
            if not pairs[0][1] <= int(tick) <= pairs[-1][1]:
                continue
            data = passes(list(map(float, stamps)))
            if not data:
                output['incomplete'] += 1
                continue
            bucket = groups['updated' if int(changes) else 'reused']
            for name, elapsed in data.items():
                bucket[name].append(elapsed)
    if not groups:
        raise ValueError('No complete GPU samples overlap this recording')
    output['gpu_ms'] = {group: {name: stats(values) for name, values in bucket.items()}
                        for group, bucket in groups.items()}
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path, help='Simulator folder with passes.tsv and series/01')
    parser.add_argument('--warmup-ms', type=float, default=1200)
    args = parser.parse_args()
    print(json.dumps(analyze(args.folder, args.warmup_ms), indent=2))


if __name__ == '__main__':
    main()
