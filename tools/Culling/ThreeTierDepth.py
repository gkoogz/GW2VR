"""Measure paired native depth coverage before, between and after caster draws."""
from pathlib import Path
import argparse
import numpy as np


def measure(folder, key):
    eyes = []
    for eye in 'LR':
        count = 1120 * 1000
        paths = [folder / f'{prefix}{key}-{eye}.bin' for prefix in ('depth', 'tier')]
        if any(p.stat().st_size != count * size for p, size in zip(paths, (8, 4))):
            raise ValueError(f'{key}-{eye} has wrong capture dimensions')
        a, b = np.fromfile(paths[0], '<f4').reshape(2, count)
        t = np.fromfile(paths[1], '<f4')
        if not ((0 <= a) & (a <= t) & (t <= b) & (b <= 1)).all():
            raise ValueError(f'{key}-{eye} has an invalid depth interval')
        eyes.append([np.count_nonzero(z) for z in (a, t, b, b > t)])
    main, mid, final, changed = np.sum(eyes, axis=0)
    pct = 100 / (2 * count)
    return [main * pct, mid * pct, final * pct, final - mid, changed - (final - mid)]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    parser.add_argument('--keys', nargs='+', type=int, default=[28, 103, 106, 109, 126])
    args = parser.parse_args()
    folder = args.run if args.run.name == 'eyes' else args.run / 'eyes'
    print('Pair    main%   tier1%    full%  newly filled  closer depth')
    for key in args.keys:
        print(f'{key:4}' + (' %8.3f %8.3f %8.3f %12d %13d' % tuple(measure(folder, key))))
    print('Both eyes. Counts in last two columns measure only the second pass.')
