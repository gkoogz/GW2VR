"""Compare stationary eye images around an acquisition order change."""
from dataclasses import dataclass
from pathlib import Path
import argparse
import re

import numpy as np


@dataclass(frozen=True)
class Frame:
    file: Path
    number: int
    pose: tuple
    clock: float
    block: int
    position: float
    eyes: int
    scene: int
    size: int


def read(folder):
    frames = []
    # Pictures may finish saving in a different order. Use submission order
    # within the current session. Older images may already have been pruned.
    for line in (folder/'pairs.txt').read_text(encoding='utf-8', errors='replace').splitlines():
        if not line.endswith(' check 1') or ' projection ' not in line:
            continue
        p = re.fullmatch(
            r'(pair-\d+\.jpg).*? frame (\d+) .*?head yaw ([-.\d]+) pitch ([-.\d]+) roll ([-.\d]+) pos ([-.\d]+) ([-.\d]+) ([-.\d]+)'
            r' +clock ([.\d]+) ms +block (\d+) at ([.\d]+) late eyes (\d+) scene (\d+) world (\d+) check 1', line)
        if not p:
            raise ValueError('Malformed order record')
        a = p.groups()
        file = folder/a[0]
        if file.is_file():
            frames.append(Frame(file, int(a[1]), tuple(map(float, a[2:8])), float(a[8]),
                                int(a[9]), float(a[10]), *map(int, a[11:])))
    return sorted(frames, key=lambda f: f.clock)


def metric(a, b):
    # Compare each eye separately. A blink in one eye must not be averaged
    # away by the other one. JPEG noise has a non-zero floor.
    if a.shape != b.shape or a.ndim != 2 or a.shape[1] % 2 or not a.size:
        raise ValueError('Mismatched stereo crops')
    rows = []
    for x, y in zip(np.hsplit(a, 2), np.hsplit(b, 2)):
        diff = np.abs(x.astype(np.int16) - y.astype(np.int16))
        def energy(z):
            return float(np.mean(np.abs(np.diff(z.astype(np.int16), axis=1))))
        rows.append([float(np.mean(diff)), 100*float(np.mean(diff>16)), energy(y)-energy(x)])
    return np.array(rows)


def eligible(a, b):
    if (a.eyes not in (0,2) or b.eyes not in (0,2)):
        return 'eyes acquired in different orders'
    if b.number != a.number+1 or not 0 < b.clock-a.clock < 150:
        return 'missing pair or long gap'
    if a.size != b.size or not a.size:
        return 'world size changed or unknown'
    if np.max(np.abs(np.subtract(a.pose[:3], b.pose[:3]))) > .03 or a.pose[3:] != b.pose[3:]:
        return 'head in motion'
    return ''


def report(frames):
    from PIL import Image
    def load(frame):
        with Image.open(frame.file) as image:
            return np.asarray(image.convert('L'))

    if not frames:
        raise ValueError('No retained pairs with order metadata. Enable order-snaps and late-alternate in the rig.')
    changes = 0
    for i, (a, b) in enumerate(zip(frames, frames[1:])):
        if a.block == b.block and a.eyes == b.eyes:
            continue
        if b.block != a.block+1 and b.clock-a.clock>1000:
            continue
        print(f'Block {a.block} to {b.block}, frames {a.number} to {b.number}, '
              f'late eyes {a.eyes} to {b.eyes}, world {a.size}, {(b.clock-a.clock):.1f} ms')
        reason = eligible(a, b)
        if reason:
            print('  Check manually, '+reason)
            continue
        if a.eyes == b.eyes:
            print('  Same order across minute boundary')
            continue
        controls = []
        for j in range(max(i-6, 0), min(i+7, len(frames)-1)):
            x, y = frames[j], frames[j+1]
            if (x.eyes != y.eyes or x.size != a.size or eligible(x,y)
                    or abs(x.clock-a.clock)>400 or (x.scene==y.scene)!=(a.scene==b.scene)):
                continue
            controls.append(metric(load(x), load(y)))
        step = metric(load(a), load(b))
        print('  %s, %d adjacent same-order controls' % (
            'new world' if a.scene != b.scene else 'same world', len(controls)))
        for idx, eye in enumerate('LR'):
            def show(row):
                return 'mean |delta| %.3f, >16 levels %.2f%%, edge energy change %+.3f'%tuple(row)
            print('  '+eye+'  '+show(step[idx]))
            if controls:
                print('     control median  '+show(np.median(controls, axis=0)[idx]))
        changes += 1
    print(f'{changes} measurable order changes. Inspect the eye images and dropped-pair counts before deciding.')
    return changes


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder', type=Path, help='out folder of a single desk rig session')
    args = p.parse_args()
    try:
        report(read(args.folder))
    except (OSError, ValueError) as exc:
        p.error(str(exc))
