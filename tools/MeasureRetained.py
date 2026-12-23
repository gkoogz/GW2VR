"""Count stereo replay submissions and optional left-eye ownership evidence.

A zero here means no final pixels in the diagnostic image. It is never proof
that the material may be dropped in a different pass, pose or eye. Inputs
are GW2VR audit folders. The report contains counts only, never paths or RGB.
"""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path


def read_tags(file, count):
    import numpy as np

    # The add-on writes binary RGB PPM, without comments or extra padding.
    with file.open('rb') as f:
        if f.readline() != b'P6\n':
            raise ValueError('Expected raw PPM')
        w, h = map(int, f.readline().split())
        if min(w, h) < 1 or max(w, h) > 16384 or f.readline() != b'255\n':
            raise ValueError('Invalid ownership image')
        values = np.fromfile(f, dtype=np.uint8, count=w * h * 3)
        if len(values) != w * h * 3 or f.read(1):
            raise ValueError('Ownership image size mismatch')
    pixels = values.reshape((-1, 3))
    # A cleared pixel has no tag. Keep the exact marker in EyeOwners.h.
    red, green, _ = pixels[pixels[:, 2] == 127].T
    ids = red.astype(np.uint16) + green.astype(np.uint16) * 256
    if not len(ids) or ids.min() == 0 or ids.max() > count:
        raise ValueError('No usable ownership tags or unknown draw ordinal')
    return np.bincount(ids, minlength=count + 1)


def summarize(folders):
    total = Counter()
    submitted, observed = Counter(), Counter()
    for directory in sorted({Path(d).resolve() for d in folders}):
        groups = defaultdict(list)
        with (directory / 'owners.tsv').open() as f:
            for line in f:
                data = line.strip()
                if not data or data.startswith('#'):
                    continue
                pose, index, _, _, n, _, instances, merged = map(int, data.split()[:8])
                if min(n, instances) <= 0 or pose < 0 or merged not in (0, 1):
                    raise ValueError('Invalid ownership row')
                groups[pose].append((index, n * instances, 'retained' if merged else 'primary'))
        for pose, rows in groups.items():
            if len(rows) > 65535 or any(i != row[0] for i, row in enumerate(rows, 1)):
                raise ValueError('Missing, duplicated or unrepresentable draw ordinal')
            if not any(kind == 'primary' for _, _, kind in rows):
                raise ValueError('Missing primary draws')
            total['views'] += 1
            total['views_with_retained'] += any(kind == 'retained' for _, _, kind in rows)
            # Size-only comparison with NativeStereo::measureHistory.
            # An audit pose can combine multiple headings and omits hidden
            # calls. Do not use this as a measured skip count or a gate.
            possible = sum(n for _, n, kind in rows
                           if kind == 'retained' and 2048 <= n <= 98304)
            total['retained_indices_in_size_range'] += possible
            if possible >= 262144:
                total['poses_over_size_threshold'] += 1
                total['indices_in_range_in_large_poses'] += possible
            image = directory / f'{pose:02d}-0-owners.ppm'
            tags = read_tags(image, len(rows)) if image.is_file() else None
            if tags is not None:
                total['left_eye_images'] += 1
            for i, indices, kind in rows:
                submitted[kind + '_draws'] += 1
                submitted[kind + '_indices'] += indices
                if tags is None:
                    continue
                observed[kind + '_draws'] += 1
                observed[kind + '_indices'] += indices
                observed[kind + '_pixels'] += int(tags[i])
                if not tags[i]:
                    observed[kind + '_empty_draws'] += 1
                    observed[kind + '_empty_indices'] += indices
    if not total['views']:
        raise ValueError('No ownership rows')
    return {**total, 'submitted': dict(submitted), 'imaged_only': dict(observed)}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path, nargs='+', help='Audit folder or a parent of audit folders')
    roots = parser.parse_args().root
    print(json.dumps(summarize(f.parent for r in roots for f in r.rglob('owners.tsv')),
                     indent=2, sort_keys=True))
