"""Compare two complete, explicitly chosen stretches of one live session."""
from pathlib import Path
from statistics import median
import argparse

from session import lighting_groups, windows


RATES = ('game', 'fresh', 'shown_rate', 'stereo', 'pose_age', 'pose_p90', 'age', 'p95', 'gpu', 'light')
COUNTS = ('held100', 'backward', 'mixed', 'mismatch', 'incomplete', 'expired', 'not_copied')


def interval(rows, bounds):
    first, last = bounds
    data = [w for w in rows if first <= w['serial'] <= last]
    if (len(data) < 3 or len(data) != last-first+1 or
            any(w['serial'] != first+i for i, w in enumerate(data))):
        raise ValueError('Choose at least three consecutive complete windows per interval')
    groups = lighting_groups(data)
    if len(groups) != 1 or len(next(iter(groups.values()))) != len(data):
        raise ValueError('An interval has incomplete counters or changes focus, size, motion or settings')
    key, samples = next(iter(groups.items()))
    if key[4] == 'unknown' or any(k not in w for w in samples for k in RATES+COUNTS):
        raise ValueError('Missing player, timing or eye consistency data')
    if any(w.get('light_requested', w['light_rate']) != w['light_rate'] or
           w.get('cap_min') != w.get('cap_max') or w['across'] for w in samples):
        raise ValueError('Lighting unavailable, scenery limit changed or historical cross-scene trial')
    context = {(w['world_height'], w['eye_height'], w.get('order'), w.get('cap_min')) for w in samples}
    if len(context) != 1:
        raise ValueError('Height, image order or scenery limit changed within an interval')
    return key[:-2]+context.pop(), key[-2:], samples


def compare(rows, before, after):
    if max(before[0], after[0]) <= min(before[1], after[1]):
        raise ValueError('Intervals overlap')
    ka, mode_a, a = interval(rows, before)
    kb, mode_b, b = interval(rows, after)
    if ka != kb:
        raise ValueError('Use the same session, picture sizes, motion class, image order and scenery limit')
    if mode_a == mode_b:
        raise ValueError('Choose intervals with different scenery settings')
    run, eye, world, scale, motion, wh, eh, order, limit = ka
    print(f'Session {run}, {motion}, eye {eye}x{eh:g}, world {world}x{wh:g}, '
          f'adaptive {scale}, order {order}, scenery limit {limit} MiB')
    print(f'(Lighting, updates) {mode_a} to {mode_b}. Windows {len(a)} and {len(b)}.')
    print('Medians per window. Rates per second, times in ms.')
    print(f'{"Metric":16s} {"Before":>9s} {"After":>9s} {"Change":>10s}')
    for k in RATES:
        x, y = (median(w[k] for w in group) for group in (a, b))
        delta = f'{(y-x)/x:+.1%}' if x else 'n/a'
        print(f'{k:16s} {x:9.2f} {y:9.2f} {delta:>10s}')
    print('Event totals. Intervals can have different durations.')
    for k in COUNTS:
        x, y = (sum(w[k] for w in group) for group in (a, b))
        print(f'{k:16s} {x:9.0f} {y:9.0f}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--session', type=int, help='Zero-based, last by default')
    for name in ('before', 'after'):
        parser.add_argument('--'+name, nargs=2, required=True, type=int, metavar=('FIRST', 'LAST'))
    args = parser.parse_args()
    with args.log.open(encoding='utf-8', errors='replace') as f:
        rows = list(windows(f))
    if not rows:
        parser.error('No stereo windows found')
    run = rows[-1]['session'] if args.session is None else args.session
    try:
        compare([w for w in rows if w['session'] == run], args.before, args.after)
    except ValueError as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
