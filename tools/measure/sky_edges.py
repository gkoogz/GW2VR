"""Find straight steps in the sky of a completed, pre-HUD geometry recording.

Measure discontinuities that follow a cube-face texel centre over a long
range. An unoccluded high-contrast cloud, tree drawn without depth, or effect
can still be a false positive. Always compare the original eye image. For the
rig's optional sky planes also show the original fourth-level time variance.
"""
import argparse
from pathlib import Path
import numpy as np


def read_image(path):
    with path.open('rb') as f:
        if f.readline().strip() != b'P6':
            raise ValueError('Need an RGB image from the geometry recorder')
        width, height = map(int, f.readline().split())
        if f.readline().strip() != b'255':
            raise ValueError('Need 8-bit channels')
        data = np.fromfile(f, np.uint8)
    return data.reshape(height, width, 3)


def directions(view, basis, width, height, x, y):
    q, w = view[10:13], view[13]
    l, r, d, u = view[17:21]
    p = np.column_stack((l+(r-l)*x/width, u+(d-u)*y/height, -np.ones_like(x)))
    p += 2*np.cross(q, np.cross(q, p)+w*p)
    outside = (p[:, 2] >= 0) | (np.abs(p[:, :2]) >= -p[:, 2:3]*view[6:8]).any(axis=1)
    return p @ basis, outside


def cubemap(ray):
    norm = np.abs(ray).max(axis=1)
    if not np.all(norm > 0):
        raise ValueError('Invalid directions')
    x, y, z = (ray / norm[:, None]).T
    axis = np.argmax(np.abs(ray), axis=1)
    face = 2*axis+(ray[np.arange(len(axis)), axis] < 0)
    # D3D texture-cube faces. An integer coordinate is a cell edge.
    s = np.choose(face, [-z, z, x, x, x, -x])
    t = np.choose(face, [-y, -y, z, -z, -y, -y])
    return face, 512*(1+s), 512*(1+t)


def moments(path):
    files = (path/'sky-light-4.f16', path/'sky-age-4.f32')
    if not all(f.is_file() for f in files):
        return None
    return tuple(np.fromfile(f, t).astype(float).reshape(6, 16, 16, 4)
                 for f, t in zip(files, (np.float16, np.float32)))


def variance(fields, face, x, y):
    # Interior only. A face edge would need seamless filtering across faces.
    p = np.column_stack((x, y))/64-.5
    a = np.floor(p).astype(int)
    good = ((a >= 0) & (a < 15)).all(axis=1)
    if not good.all():
        return None
    xx, yy = a.T
    u, v = (p-a).T
    def sample(t):
        return sum(t[face, yy+j, xx+i]*w[:, None] for i, j, w in
                   [(0, 0, (1-u)*(1-v)), (1, 0, u*(1-v)), (0, 1, (1-u)*v), (1, 1, u*v)])
    weight = sample(fields[0])[:, 3]
    m = sample(fields[1]) / np.maximum(weight[:, None], 1.e-8)
    return weight, np.maximum(0, m[:, 1]-m[:, 0]**2)


def edges(path, threshold=5):
    if not (path/'complete').exists():
        raise ValueError(f'Incomplete recording {path.name}')
    view = np.atleast_2d(np.loadtxt(path/'eyes.tsv'))[0]
    camera = np.loadtxt(path/'camera.tsv').ravel()
    front, up = camera[2:5], camera[5:8]
    basis = np.array((np.cross(up, front), up, -front))
    image = read_image(path/'00-0-final.ppm')
    h, w = image.shape[:2]
    z = np.fromfile(path/'00-0-native-depth.f32', np.float32)
    if z.size != h*w:
        raise ValueError('Only same-size native depth and final image supported')
    z = z.reshape(h, w)
    clear = np.ones_like(z, bool)
    for step in (-3, -1, 0, 1, 3):
        for axis in (0, 1):
            clear &= np.roll(z, step, axis=axis) == 0
    clear[:4] = clear[-4:] = False
    clear[:, :4] = clear[:, -4:] = False
    grey = image.mean(axis=2, dtype=np.float32)
    group = {}
    for dx, dy in ((1, 0), (0, 1)):
        change = np.abs(grey - np.roll(grey, (-dy, -dx), axis=(0, 1)))
        yy, xx = np.where((change >= threshold) & clear &
                          np.roll(clear, (-dy, -dx), axis=(0, 1)))
        p = xx+.5+dx*.5
        q = yy+.5+dy*.5
        r, outside = directions(view, basis, w, h, p, q)
        face, s, t = cubemap(r)
        eligible = outside & (r[:, 1] > .10*np.linalg.norm(r, axis=1))
        for axis, a, other in (('u', s, t), ('v', t, s)):
            line = np.floor(a/64)*64+32
            for i in np.flatnonzero(eligible & (np.abs(a-line) <= 1.25)):
                key = int(face[i]), axis, int(line[i])
                group.setdefault(key, []).append((other[i], float(change[yy[i], xx[i]]),
                                                  xx[i], yy[i], dx, dy))
    fields = moments(path)
    for key, hits in sorted(group.items(), key=lambda item:-len(item[1])):
        face, axis, boundary = key
        if len(hits) < 12:
            continue
        # Disjoint hits across a face are weak evidence. Require a contiguous run.
        runs = [[]]
        for hit in sorted(hits):
            if runs[-1] and hit[0]-runs[-1][-1][0] > 3:
                runs.append([])
            runs[-1].append(hit)
        run = max(runs, key=len)
        if len(run)<12 or run[-1][0]-run[0][0]<12:
            continue
        _, peak, x, y, dx, dy = max(run, key=lambda item:item[1])
        diag = ''
        if fields is not None:
            rr, _ = directions(view, basis, w, h, np.array([x+.5, x+.5+dx]),
                               np.array([y+.5, y+.5+dy]))
            ff, ss, tt = cubemap(rr)
            data = variance(fields, ff, ss, tt)
            if data is not None:
                weight, spread = data
                diag = f' support {weight.round(3)} variance {spread.round(3)}'
        yield (f'face {face} {axis}={boundary} contiguous {len(run)} steps, '
               f'peak {peak:.1f} at ({x}, {y}){diag}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('paths', nargs='+', type=Path)
    parser.add_argument('--threshold', type=float, default=5)
    args = parser.parse_args()
    for folder in args.paths:
        lines = list(edges(folder, args.threshold))
        print(folder.name, len(lines), 'candidate edges')
        for line in lines[:5]:
            print(' ', line)
