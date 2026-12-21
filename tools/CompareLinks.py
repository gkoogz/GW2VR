"""Check a completed compare-links take against the full material shader.

The private renderer issues two independent draws of each sampled view.
Require nonempty stereo coverage, both affected passes, and exact bytes.
Use the per-take directory that contains links.tsv, not its parent.
"""
import argparse
import json
import math
from pathlib import Path
import struct


def color(path):
    with path.open('rb') as src:
        if src.readline(16) != b'P6\n':
            raise ValueError(f'Invalid header in {path.name}')
        w, h = map(int, src.readline(64).split())
        if min(w, h) < 1 or max(w, h) > 8192 or src.readline(16) != b'255\n':
            raise ValueError(f'Invalid dimensions or bit depth in {path.name}')
        size = w*h*3
        data = src.read(size+1)
        if len(data) != size or data.count(data[0]) == size:
            raise ValueError(f'Empty or incomplete {path.name}')
    return (w, h), data


def depth(path, size):
    if path.stat().st_size != size*4:
        raise ValueError(f'Invalid depth size in {path.name}')
    data = path.read_bytes()
    # Hardware depth clears to zero. A plane of all clear values cannot
    # demonstrate coverage. Inspect the control once, equality covers both.
    if not any(0 < v < 1 for v, in struct.iter_unpack('<f', data)):
        raise ValueError(f'Empty {path.name}')
    return data


def analyze(take):
    take = Path(take)
    if not (take/'complete').is_file():
        raise ValueError('Expected a complete take')
    counts = {}
    passes = ('links-main-full', 'links-effects-full')
    for line in (take/'links.tsv').read_text(encoding='ascii').splitlines():
        number, eye, name, count = line.split()
        pose, eye, n = int(number), int(eye), int(count)
        key = pose, eye, name
        if (key in counts or pose < 0 or eye not in (0, 1) or
                name not in passes or n <= 0):
            raise ValueError(f'Invalid coverage record {line!r}')
        counts[key] = n
    poses = sorted({k[0] for k in counts})
    if not poses:
        raise ValueError('No shader substitutions recorded')

    size = None
    files = 0
    mismatches = []
    for pose in poses:
        for eye in (0, 1):
            prefix = f'{pose:02}-{eye}-'
            for name in (*passes, 'links-z-full'):
                is_depth = name == 'links-z-full'
                if not is_depth and (pose, eye, name) not in counts:
                    raise ValueError(f'Missing substitutions for {prefix}{name}')
                suffix = '.f32' if is_depth else '.ppm'
                control = take/(prefix+name+suffix)
                live = take/(prefix+name.replace('-full', '-live')+suffix)
                if is_depth:
                    a = depth(control, math.prod(size))
                    b = live.read_bytes()
                else:
                    shape, a = color(control)
                    size = size or shape
                    live_shape, b = color(live)
                    if shape != size or live_shape != size:
                        raise ValueError(f'Inconsistent dimensions for {prefix}{name}')
                if a != b:
                    mismatches.append(control.name)
                files += 1
    return dict(poses=poses, dimensions=size, substitutions=sum(counts.values()),
                compared=files, mismatches=mismatches)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('take', type=Path)
    try:
        result = analyze(parser.parse_args().take)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))
    raise SystemExit(int(bool(result['mismatches'])))
