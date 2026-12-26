"""Compare scenery lighting on the same recorded inputs in alternating order.

Each report covers only lighting for a pair of views from one recorded eye.
It includes the cost of saving anchors. Use the game's counters separately
for the actual blend of scene ages, moving characters and headset delivery.
"""
import argparse
import csv
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
import numpy as np

from repeat import PATHS, read_times, difference

# The median interval in a gentle turn in the game was a fraction of
# one degree. A 3-degree benchmark alone misses sub-pixel shimmer.
PATHS = {**PATHS, 'micro': {'GW2VR_COST_TURN': '0.012'},
         'sway': {'GW2VR_COST_MOVE': '0.0002'},
         'gentle': {'GW2VR_COST_TURN': '0.085'},
         'lean': {'GW2VR_COST_MOVE': '0.012'}}


def run(exe, folder, pose, rate, path, size, samples, dump, age):
    env = {k: v for k, v in os.environ.items() if not k.startswith(('GW2VR_COST_', 'GW2VR_SWITCH_'))}
    env.update(GW2VR_COST_SCENERY=str(rate), GW2VR_COST_AGE=str(age),
               GW2VR_COST_HASH='1', GW2VR_COST_DUMP=str(dump))
    if path != 'first':
        env.update(GW2VR_COST_REPEAT='1', **PATHS[path])
    cmd = [str(exe), '--gpu', '--scale', str(size), str(size), str(samples), str(pose)]
    proc = subprocess.run(cmd, env=env, cwd=folder, text=True, capture_output=True, timeout=180)
    if proc.returncode:
        raise RuntimeError(proc.stderr[-900:])
    costs = read_times(proc.stdout, size, pose, samples)
    stamp = re.search(r'hash pose \d+ color \w+ depth (\w+)', proc.stderr)
    if not stamp:
        raise ValueError('LightingCost did not return a depth hash')
    coverage = -1
    if rate:
        result = re.search(r'scenery recorded (\d+) read (\d+) accepted (-?\d+)', proc.stderr)
        if not result:
            raise ValueError('Missing cache telemetry')
        records, reads, coverage = map(int, result.groups())
        expected = samples + 2
        if records != expected or reads != (0 if path == 'first' else expected):
            raise ValueError(f'Unexpected cache decisions for {path}: {records} writes, {reads} reads')
    image = np.fromfile(dump, np.uint8).reshape(size, size, 4)
    dump.unlink()
    return costs, stamp[1], image, coverage


def compare(args, writer, tmp):
    for name, folder, pose in args.scene:
        for path in args.motion:
            base, trial, accept = [], [], []
            for i in range(args.rounds):
                data = {}
                for mode in ((0, 1) if i % 2 == 0 else (1, 0)):
                    data[mode] = run(args.exe, folder, int(pose), mode, path, args.size,
                                     args.samples, tmp / 'picture.bin', args.age)
                t0, depth0, frame0, _ = data[0]
                t1, depth1, frame1, fraction = data[1]
                if depth0 != depth1:
                    raise AssertionError(f'{name} {path} changed depth')
                errors = difference(frame0, frame1)
                if path in ('first', 'still') and errors[3] > 1:
                    raise AssertionError(f'{name} {path} changed stationary lighting by {errors[3]}')
                base.append(float(np.median(t0)))
                trial.append(float(np.median(t1)))
                accept.append(fraction)
                for j, (a, b) in enumerate(zip(t0, t1)):
                    writer.writerow([name, pose, args.size, path, args.age, i, j, a, b, fraction, *errors])
            ms0, ms1 = np.median(base), np.median(trial)
            print(f'{name:14} {path:6}  {ms0:6.3f} -> {ms1:6.3f} ms  '
                  f'{(ms0-ms1)/ms0:+6.1%} saved   {np.median(accept):4.0f}/1000 reused   '
                  f'{errors[0]:5.2f} mean, {errors[1]:5.2f}% >8, {errors[2]:5.2f}% >20, max {errors[3]}',
                  flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--scene', nargs=3, action='append', required=True, metavar=('NAME', 'DIRECTORY', 'POSE'))
    parser.add_argument('--size', default=1822, type=int)
    parser.add_argument('--rounds', default=4, type=int)
    parser.add_argument('--samples', default=8, type=int)
    parser.add_argument('--age', default=28, type=int)
    parser.add_argument('--motion', nargs='+', choices=['first', *PATHS],
                        default=['first', 'still', '1deg', '3deg', '6deg', '20cm', '40cm'])
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    args.exe = args.exe.resolve(strict=True)
    if not (0 < args.age < 125 and 1 <= args.rounds <= 30 and 1 <= args.samples <= 30 and 32 <= args.size <= 3739):
        parser.error('Invalid age, rounds, samples or eye size')
    with TemporaryDirectory() as temporary, args.out.open('x', newline='', encoding='utf-8') as report:
        writer = csv.writer(report)
        writer.writerow(('scene', 'pose', 'size', 'path', 'age_ms', 'round', 'sample', 'direct_ms', 'cache_ms',
                         'coverage_per_mille', 'mean_absolute_max_rgb', 'over8_pct', 'over20_pct', 'worst'))
        compare(args, writer, Path(temporary))


if __name__ == '__main__':
    main()
