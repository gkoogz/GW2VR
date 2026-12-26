"""Read opt-in copy-census lines produced by the simulated headset."""
import argparse
from collections import defaultdict
from pathlib import Path
import re


PREFIX = re.compile(
    r'Capture copies (\d+)\. (captured|full) x(\d+), surface span (\d+\.\d+) ms\.(.*)$')
FAMILIES = {'constants', 'geometry', 'streams', 'materials', 'colour',
            'depth', 'lighting', 'particles'}


def parse(lines):
    for number, line in enumerate(lines, 1):
        if 'Capture copies ' not in line:
            continue
        match = PREFIX.search(line.strip())
        if not match:
            raise ValueError('Malformed copy record at line %d' % number)
        serial, kind, frames, span, rest = match.groups()
        counts = {}
        items = rest.split()
        if len(items) % 2 or not int(frames):
            raise ValueError('Incomplete window at line %d' % number)
        for family, data in zip(items[::2], items[1::2]):
            fields = data.split('/')
            if (family not in FAMILIES or family in counts or
                    len(fields) != 4 or not all(x.isdecimal() for x in fields)):
                raise ValueError('Invalid copy totals at line %d' % number)
            calls, size, in_calls, in_size = map(int, fields)
            if in_calls > calls or in_size > size:
                raise ValueError('Surface exceeds total at line %d' % number)
            counts[family] = (calls, size, in_calls, in_size)
        yield kind, int(serial), int(frames), float(span), counts


def totals(windows):
    # The log aggregates over different numbers of pictures. Weight spans by
    # their actual number of valid timestamps and keep the frame types apart.
    groups = {}
    for kind, _, n, ms, data in windows:
        g = groups.setdefault(kind, dict(frames=0, windows=0, span=0., bins=defaultdict(
            lambda: [0, 0, 0, 0])))
        g['span'] += n * ms
        g['frames'] += n
        g['windows'] += 1
        for name, counts in data.items():
            for i, v in enumerate(counts):
                g['bins'][name][i] += v
    if not groups:
        raise ValueError('No copy data. Use flag copy-census 1 on the desk rig.')
    return groups


def report(groups):
    for kind, group in groups.items():
        frames = group['frames']
        print('%s   %d windows   %d frames   %.3f ms mean surface span' %
              (kind, group['windows'], frames, group['span'] / frames))
        print('                           whole picture             during surfaces')
        print('  family                 calls      MiB              calls      MiB')
        bins = sorted(group['bins'].items(), key=lambda p: -p[1][3])
        total = [sum(v[i] for _, v in bins) for i in range(4)]
        for name, (a, b, c, d) in bins + [('all measured', total)]:
            print('  %-16s   %8.1f %8.3f           %8.1f %8.3f' %
                  (name, a/frames, b/frames/2**20, c/frames, d/frames/2**20))
    print('Per picture. Source payload on measured paths only. The span includes other GPU work and waits.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    try:
        with args.log.open(encoding='utf-8', errors='replace') as lines:
            report(totals(parse(lines)))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
