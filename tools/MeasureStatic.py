"""Compare --sequence replays on identical static-camera captures.

Run LitStereoTests --sequence TAG 0 1 2 8 10 12 14 15 for each build in the
burst directory. Then run MeasureStatic.py DIRECTORY TAG [TAG ...]. Only
the left eye is replayed. This is a lighting stability test, not an estimate
of flicker from animation, headset motion, or the headset display.
"""
from pathlib import Path
import argparse
import numpy as np
from PIL import Image


def measure(path, tags):
    rows = np.loadtxt(path / 'eyes.tsv', ndmin=2)
    rows = rows[rows[:, 1] == 0]
    if len(rows) < 3 or np.any(np.diff(rows[:, 2]) <= 0) or np.any(np.ptp(rows[:, 3:21], axis=0) > 1e-6):
        raise ValueError('Expected fresh captures at a fixed eye pose, resolution and lens')
    cams = np.loadtxt(path / 'camera.tsv', ndmin=2)
    if not np.array_equal(cams[:, 0], rows[:, 0]) or np.any(np.ptp(cams[:, 1:10], axis=0) > 1e-5):
        raise ValueError('The source camera moved or samples are missing')
    stems = [f'{int(r[0]):02d}-0-' for r in rows]
    row = rows[0]
    sw, sh = row[3:5].astype(int)
    with Image.open(path / (stems[0] + 'native.ppm')) as image:
        w, h = image.size

    def depth(stem, name, shape=(h, w)):
        return np.fromfile(path / (stem + name + '.f32'), '<f4').reshape(shape)

    def swing(name, coords=None):
        lo = hi = None
        for stem in stems:
            with Image.open(path / (stem + name + '.ppm')) as im:
                data = np.asarray(im)
                if coords is not None:
                    data = data[coords]
                lo = data if lo is None else np.minimum(lo, data)
                hi = data if hi is None else np.maximum(hi, data)
        return (hi - lo).max(axis=-1)

    raw = np.stack([depth(k, 'native-depth') for k in stems])
    foreground = (raw.min(0) > 0) & (np.ptp(raw, axis=0) < .00001 * raw.min(0)) & (swing('native') < 4)
    # Compare only receivers where every version chose the same surface.
    common = foreground.copy()
    for tag in tags:
        for k, stem in enumerate(stems):
            after = depth(stem, 'recheck-' + tag)
            common &= np.abs(after - raw[k]) <= 1e-6
    y, x = np.where(common)
    if not len(y):
        raise ValueError('No stable corresponding receivers')
    xy = (np.c_[x, y] + .5) / (w, h) * (row[[18, 19]] - row[[17, 20]]) + row[[17, 20]]
    ray = np.c_[xy, -np.ones(len(y))]
    rot = row[10:13]
    ray += 2 * np.cross(rot, np.cross(rot, ray) + row[13] * ray)
    hit = row[14:17] + ray * (.08 / raw[0, y, x, None])
    z = -hit[:, 2]
    uv = .5 + hit[:, :2] / np.maximum(z[:, None], .001) * [.5 / row[6], -.5 / row[7]]
    sx, sy = np.floor(uv * [sw, sh]).astype(int).T
    inside = (z > .08) & (sx >= 1) & (sx < sw - 1) & (sy >= 1) & (sy < sh - 1)
    sx, sy = sx.clip(1, sw - 2), sy.clip(1, sh - 2)
    bad = np.zeros(len(y), bool)
    for stem in stems:
        source = depth(stem, 'depth', (sh, sw))[sy, sx] * row[5]
        bad |= np.abs(source - z) > np.maximum(.015, .01 * z)
    delta = swing('clean')
    quiet = inside.copy()
    for j in (-1, 0, 1):
        for i in (-1, 0, 1):
            quiet &= delta[sy + j, sx + i] <= 4
    print(f'{path.name}: {len(rows)} frames, {len(y)}/{foreground.sum()} stable receivers kept')
    print('group                samples   swing>16  percent   mean  p99   version')
    for tag in tags:
        change = swing('recheck-' + tag, (y, x))
        for name, mask in [('depth matched', quiet & ~bad), ('depth mismatch', quiet & bad),
                           ('outside support', ~inside), ('changing source', inside & ~quiet)]:
            if not mask.any():
                continue
            sample = change[mask]
            n = int((sample > 16).sum())
            print(f'{name:20s} {len(sample):7} {n:9} {100*n/len(sample):7.3f}% '
                  f'{sample.mean():6.2f} {np.percentile(sample,99):4.0f}   {tag}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path', type=Path)
    parser.add_argument('tags', nargs='+')
    args = parser.parse_args()
    measure(args.path, args.tags)
