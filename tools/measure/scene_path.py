"""Where did a game frame wait before it reached both eyes?

Only combine rows from one uninterrupted capture epoch. Times in all four
files are steady milliseconds. A submitted pair is not a display refresh.
"""
from argparse import ArgumentParser
from pathlib import Path
import numpy as np

INPUTS = {
    'transfers': 'scene lane prefetched began sealed gpu read sent received lights uploaded launch',
    'builders': 'scene begin end',
    'adoptions': 'scene start',
    'pairs': 'frame scene generation age width end'
}
STEPS = 'draw fence pickup decode queue lights other launch dispatch build ready show'.split()


def read(path, name):
    names = INPUTS[name].split() + ['lost']
    rows = np.genfromtxt(Path(path)/(name+'.csv'), names=True, delimiter=',',
                         usecols=names, dtype=float, ndmin=1)
    if not len(rows) or any(not np.isfinite(rows[k]).all() for k in names):
        raise ValueError(f'{name} is empty or has nonfinite counters')
    if np.any(rows['lost']):
        raise ValueError(f'Queue overflow in {name}')
    return rows


def summary(t, b, a, p, start, stop):
    if not np.isfinite([start, stop]).all() or stop <= start:
        raise ValueError('Require a positive interval on the eye clock')
    if np.any(np.diff(p['end']) <= 0) or np.any(np.diff(p['frame']) != 1):
        raise ValueError('Submission clock gap or frame reset')
    cut = (p['end'] >= start) & (p['end'] < stop)
    pairs = p[cut]
    if len(pairs) < 2 or len(np.unique(pairs['generation'])) != 1 or np.any(pairs['scene'] <= 0):
        raise ValueError('Use an interval of one active generation')
    if np.any(np.diff(pairs['scene']) < 0) or np.any(pairs['width'] <= 0):
        raise ValueError('Invalid scene order or width')
    for raw in (t, b, a):
        if np.any(np.diff(raw['scene']) <= 0):
            raise ValueError('Repeated or out-of-order scene, split the capture epochs first')
    # Never credit a late repeat of a frame that was already visible at
    # the start. Count distinct first deliveries and unmatched receipts.
    indices = np.nonzero(np.diff(pairs['scene']) > 0)[0]+1
    first = pairs[indices]
    if not len(first):
        raise ValueError('No scene changes')
    chosen = first['scene']
    for raw in (t, b, a):
        chosen = np.intersect1d(chosen, raw['scene'], assume_unique=True)
    if not len(chosen):
        raise ValueError('No linked scenes')
    u, v, z, shown = [d[np.searchsorted(d['scene'], chosen)] for d in (t, b, a, first)]
    if np.any((u['lane'] != 0) & (u['lane'] != 1)):
        raise ValueError('Unknown producer lane')
    # GPU may be unknown on an otherwise valid capture. Exclude it from
    # the breakdown and report how many rows actually have every timestamp.
    stamps = np.column_stack([u[k] for k in INPUTS['transfers'].split()[3:]] +
                             [v['begin'], v['end'], z['start'], shown['end']])
    complete = np.all(stamps > 0, axis=1)
    intervals = np.diff(stamps[complete], axis=1)
    if not len(intervals):
        raise ValueError('No complete timeline')
    if np.any(intervals < -.001):
        raise ValueError('Backwards transfer clock')
    dt = np.diff(pairs['end'])
    span = dt.sum()*.001
    return dict(frames=len(pairs), changes=len(first), joined=len(chosen), timed=len(intervals),
                secondary=np.count_nonzero(u['lane']), fps=len(dt)/span, worlds=len(first)/span,
                width=np.mean(pairs['width']), age=np.mean(pairs['age']),
                p95step=np.percentile(dt, 95), p95age=np.percentile(pairs['age'], 95),
                total=intervals.sum(axis=1).mean(), stages=np.maximum(intervals, 0).mean(axis=0))


def load(path):
    return tuple(read(path, k) for k in INPUTS)


def show(name, report):
    print(name, *(round(v, 2) for k, v in report.items() if k != 'stages'),
          *(round(v, 2) for v in report['stages']))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('session', type=Path)
    parser.add_argument('sight', type=Path, nargs='+', help='sight capture text files with clock in column 2')
    parser.add_argument('--skip-ms', type=float, default=950)
    parser.add_argument('--duration-ms', type=float, default=11850)
    args = parser.parse_args()
    data = load(args.session)
    header = True
    for path in args.sight:
        times = np.loadtxt(path, usecols=1, ndmin=1)
        start = times[0]+args.skip_ms
        if args.skip_ms < 0 or not np.all(np.diff(times) > 0) or start+args.duration_ms > times[-1]:
            raise ValueError(f'Unusable capture interval in {path}')
        result = summary(*data, start, start+args.duration_ms)
        if header:
            print('take', *list(result)[:-1], *STEPS)
            header = False
        show(path.stem, result)


if __name__ == '__main__':
    main()
