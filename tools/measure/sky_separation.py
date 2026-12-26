"""Find new sky discontinuities and check their projection into the left eye.

Count neighbouring far-depth samples whose original images were all smooth.
A separated receiver is allowed to change at a real effect boundary. Treat
the results as candidates, then inspect coverage and the final eye.
"""
import argparse
from collections import Counter
from pathlib import Path
import numpy as np
from sky_edges import read_image


def steps(before, after, finished, clean, depth, effect, minimum=12):
    # Arrays are signed to keep either direction of an edge.
    sky = (depth >= .998) & (depth <= 1.01) & (effect == 1)
    for dx, dy in ((1, 0), (0, 1)):
        left = np.s_[:sky.shape[0]-dy, :sky.shape[1]-dx]
        right = np.s_[dy:, dx:]
        possible = sky[left] & sky[right]
        y, x = np.nonzero(possible)
        for img, smooth in ((clean, False), (finished, True), (before, True), (after, True)):
            delta = np.abs(img[y, x].astype(np.int16)-img[y+dy, x+dx]).sum(axis=1)
            keep = delta < 9 if smooth else delta >= 3*minimum
            y, x = y[keep], x[keep]
        yield x, y, dx, dy


def sky_pixels(view, shape, x, y):
    # Infinite ray. Rotate back into the eye without IPD or boom translation.
    q, w = -view[10:13], view[13]
    lo, hi, bottom, top = view[17:21]
    ray = np.column_stack(((x * (2/view[3])-1)*view[6],
                           (1-y * (2/view[4]))*view[7], -np.ones_like(x)))
    ray += 2*np.cross(q, np.cross(q, ray)+w*ray)
    z = -ray[:, 2]
    u, v = (ray[:, :2] / np.maximum(z[:, None], 1.e-6)).T
    h, width = shape[:2]
    col = np.floor((u-lo)*width/(hi-lo)).astype(np.int64)
    row = np.floor((top-v)*h/(top-bottom)).astype(np.int64)
    inside = (z > 0) & (row >= 0) & (col >= 0) & (row < h) & (col < width)
    return np.clip(row, 0, h-1), np.clip(col, 0, width-1), inside


def owners(path, view, depth):
    if not (path/'surface.tsv').exists():
        return
    slope, offset, end = np.loadtxt(path/'surface.tsv')
    shape = depth.shape
    if not (slope >= 1 and offset < 0 and end in (.5, 1.) and view[5] > 0):
        raise ValueError('Invalid source projection')
    def read(name, fallback):
        file = path/f'00-0-{name}.f32'
        return (np.fromfile(file, np.float32).reshape(shape)
                if file.exists() else np.full(shape, fallback, np.float32))
    cover, native, readers = read('coverage', 1.), read('linked', 1.), read('readers', 0.)
    # Match the source depth convention, not the (later) replay depth.
    z = cover/np.float32(end)
    far_z = np.float32(view[5])
    slope, offset = np.float32(slope), np.float32(offset)
    eps = np.finfo(np.float32).eps
    valid = (cover > 0) & (cover < 1) & (z <= 1)
    linked = valid & (native == cover)
    measured = np.zeros_like(cover)
    np.divide(offset, z-slope, out=measured, where=valid & (z < 1))
    solid = depth*far_z
    far = (np.abs(z-(slope+offset/far_z)) <= eps) & ~linked
    far &= ~((measured > .08) & (measured < far_z) &
             (measured+np.maximum(.015, .001*solid) < solid))
    if abs((slope-np.float32(1))+offset/far_z) < 1.e-6:
        far |= z >= 1-2*eps
    # Coverage is a vertex footprint. Even an identified draw need not
    # contribute colour at the marked pixel. Report the tests separately.
    masks = np.where(valid, 1+far.astype(int)+2*linked, 0)
    masks[(readers > 0) & (readers <= 1) & (solid > .08) &
          (readers*np.minimum(solid, far_z) >= .08-2.e-6)] = 5
    return masks.astype(np.uint8)


def inspect(path, minimum=12):
    if not (path/'complete').exists():
        raise ValueError('Need a finished recording')
    view = np.atleast_2d(np.loadtxt(path/'eyes.tsv'))[0]
    if view.shape[0] < 21 or not np.isfinite(view[:21]).all() or view[1] != 0 or (
            min(view[3:8]) <= 0 or view[17] >= view[18] or view[19] >= view[20]):
        raise ValueError('Invalid left eye projection')
    if minimum <= 0:
        raise ValueError('Need a positive separation threshold')
    before, after, game, clean, eye = (
        read_image(path/f'00-0-{name}.ppm') for name in ('before', 'after', 'world', 'clean', 'final'))
    shape = clean.shape[:2]
    if [shape[1], shape[0]] != list(view[3:5]) or any(
            m.shape != clean.shape for m in (before, after, game)):
        raise ValueError('Source sizes do not match')
    def plane(name):
        return np.fromfile(path/f'00-0-{name}.f32', np.float32)
    depth, effect = (plane(name).reshape(shape) for name in ('depth', 'effect-depth'))
    # Adaptive world detail changes the raster grid without changing the
    # submitted eye. Project the original rays into each grid independently.
    raster = path/'00-0-native.ppm'
    grid = read_image(raster).shape[:2] if raster.exists() else eye.shape[:2]
    z = plane('native-depth').reshape(grid)
    marks = owners(path, view, depth)
    total = count = aligned = span = 0
    peak = 0.
    kinds = Counter()
    for x, y, dx, dy in steps(before, after, game, clean, depth, effect, minimum):
        if not x.size:
            continue
        total += len(x)
        # Count contiguous runs only, never aggregate disjoint details.
        line, along = (x, y) if dx else (y, x)
        order = np.lexsort((along, line))
        breaks = (np.diff(line[order]) != 0) | (np.diff(along[order]) != 1)
        span = max(span, np.diff(np.r_[0, np.flatnonzero(breaks)+1, len(x)]).max())
        a, b, m = sky_pixels(view, eye.shape, x+.5-dx, y+.5-dy)
        c, d, n = sky_pixels(view, eye.shape, x+.5+2*dx, y+.5+2*dy)
        i, j, first = sky_pixels(view, grid, x+.5-dx, y+.5-dy)
        k, l, second = sky_pixels(view, grid, x+.5+2*dx, y+.5+2*dy)
        valid = m & n & first & second & (z[i, j] == 0) & (z[k, l] == 0)
        contrast = np.abs(eye[a, b].astype(np.int16)-eye[c, d]).mean(axis=1)
        count += valid.sum()
        aligned += (valid & (contrast >= 6)).sum()
        if valid.any():
            peak = max(peak, contrast[valid].max())
        if marks is not None:
            names = ['clear', 'other', 'far', 'linked', 'linked-far', 'reader']
            kinds.update(' / '.join(sorted((names[i], names[j])))
                         for i, j in zip(marks[y, x], marks[y+dy, x+dx]))
    print(f'{path.name} source {total}, longest {span}, eye {aligned}/{count}, '
          f'peak {peak:.1f}, ownership {kinds.most_common(4)}')
    return total, span, count, aligned


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pairs', nargs='+', type=Path)
    parser.add_argument('--minimum', type=int, default=12)
    args = parser.parse_args()
    for folder in args.pairs:
        inspect(folder, args.minimum)
