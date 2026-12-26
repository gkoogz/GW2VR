"""Which draws really changed a horizontal row of the game colour target?

A row in the image is the input to the corresponding draw. Its difference
from the following row also includes unclassified intervening game work.
Use the route and shader family as leads. Do not infer a material's identity.
"""
import argparse
import csv
from pathlib import Path
import numpy as np
from sky_edges import read_image


ROUTES = ('between', 'late', 'disabled', 'state', 'primitive', 'shader', 'layout',
          'streams', 'ceiling', 'allocation', 'learning', 'mesh', 'overlay',
          'surface', 'position', 'pulse')


def changed(folder, start=0, end=None, threshold=1):
    if not (folder/'complete').is_file():
        raise ValueError('Need a complete surface-line recording')
    img = read_image(folder/'surface.ppm')
    with (folder/'draws.tsv').open(encoding='ascii', newline='') as f:
        rows = [{k: int(v) for k, v in r.items()}
                for r in csv.DictReader(f, delimiter=' ')]
    if not rows or len(rows)+1 != len(img):
        raise ValueError('Draw count and image height disagree')
    if end is None:
        end = img.shape[1]
    if not 0 <= start < end <= img.shape[1] or threshold < 1:
        raise ValueError('Expected a nonempty pixel range and positive threshold')
    # Process one step at a time, preserving exact byte values.
    for i, row in enumerate(rows):
        if (row['index'] != i or row['height'] != rows[0]['height'] or
                row['y'] != rows[0]['y'] or not 0 <= row['y'] < row['height']):
            raise ValueError('Rows are unrelated or out of order')
        diff = img[i+1, start:end].astype(np.int16)-img[i, start:end]
        amount = np.abs(diff).sum(axis=1)
        x = np.flatnonzero(amount >= 3*threshold)
        if not x.size:
            continue
        peak = int(amount.argmax()) + start
        # Family flags are defined by the game's draw classification.
        flags = row['flags']
        yield {**row, 'pixels': len(x), 'left': x[0]+start, 'right': x[-1]+start,
               'peak_x': peak, 'peak_change': int(amount.max())/3,
               'before': tuple(map(int, img[i, peak])), 'after': tuple(map(int, img[i+1, peak])),
               'depth': (flags >> 8) & 3, 'function': (flags >> 11) & 15,
               'src': (flags >> 16) & 31, 'dst': (flags >> 21) & 31,
               'blend': bool((flags >> 15) & 1)}


def summarize(path, start=0, end=None, threshold=1, top=12):
    changes = list(changed(path, start, end, threshold))
    leaders = sorted(changes, key=lambda r: r['pixels']*r['peak_change'], reverse=True)[:top]
    print(f'{path.name}, {len(changes)} changing intervals')
    for r in sorted(leaders, key=lambda r: r['index']):
        route = ROUTES[r['route']] if r['route'] < len(ROUTES) else 'unknown'
        blend = f"{r['src']}/{r['dst']}" if r['blend'] else 'off'
        print(f" {r['index']:4d} {r['pixels']:4d} [{r['left']}..{r['right']}]"
              f" {route} {r['count']} depth={r['depth']}/{r['function']}"
              f" blend={blend} ps={r['pixel']:016x} at {r['peak_x']}: {r['before']} -> {r['after']}")


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('paths', nargs='+', type=Path)
    p.add_argument('--start', type=int, default=0)
    p.add_argument('--end', type=int)
    p.add_argument('--minimum', type=int, default=1)
    p.add_argument('--top', type=int, default=12)
    args = p.parse_args()
    for folder in args.paths:
        summarize(folder, args.start, args.end, args.minimum, args.top)
