"""Compare a fast head sweep with a slow sweep from the same seat.

The rig's sight command keeps sparse reverse depth in both eyes, with no
colour or HUD. Match on the *rendered* eye poses. Require a solid surface
in multiple adjacent columns on two independent slow worlds before calling
an empty ray in the moving view a candidate gap. Results are fractions of
the sampled region (one eighth to three quarters of the way down each eye).

Missing depth is a proxy. Dynamic geometry, moving leaves, and a changing
world also contribute. It cannot detect a surface absent in both runs or
validate transparency. Keep the slow vs slow control and inspect images.
"""
import argparse
from pathlib import Path
import numpy as np
from light.take import quat

ROWS, COLS = 24, 224
NEAR = .08


class Sight:
    def __init__(self, path):
        self.name = path.name
        m = np.loadtxt(path.with_suffix('.txt'), ndmin=2)
        if not len(m) or m.shape[1] != 104 or not np.all(m[:, 103] == 3):
            raise ValueError('Expected a format 3 sight recording (path without extension)')
        ids = m[:, [0, *range(2, 6), *range(51, 103)]]
        if (not np.isfinite(m).all() or np.any(ids < 0) or np.any(ids != np.floor(ids))
                or np.any(np.diff(m[:, 0]) <= 0) or np.any(np.diff(m[:, 1]) <= 0)
                or np.any(m[:, 2] == 0) or np.any(m[:, 5] != 1)):
            raise ValueError('Invalid frame time, scene or tracking')
        self.sizes, self.grid = np.unique(m[:, 3:5].astype(int), axis=0, return_inverse=True)
        self.grid = self.grid.reshape(-1)
        if (np.any(self.sizes[:, 0] < COLS) or np.any(self.sizes[:, 1] < 2*ROWS)
                or self.sizes.max() > 16384):
            raise ValueError('Unsupported depth resolution or undersampled grid')
        w, h = self.sizes.T[:, :, None]
        self.x = (np.floor((np.arange(COLS)+.5)*w/COLS)+.5)/w
        self.y = (np.floor((.125+.625*(np.arange(ROWS)+.5)/ROWS)*h)+.5)/h
        self.frame, self.scene = m[:, [0, 2]].astype(np.int64).T
        self.ms, self.head, self.counts = m[:, 1], m[:, 6:12], m[:, 51:75].astype(np.int64)
        self.slots = m[:, 75:103].astype(np.int64).reshape(-1,7,4)
        self.avatar, self.observer = m[:, 45:48], m[:, 48:51]
        cam = m[:, 34:45]
        front, up = cam[:, 3:6], cam[:, 6:9]
        self.source_yaw = np.degrees(np.arctan2(front[:, 0], front[:, 2]))
        basis = np.stack((np.cross(up, front), up, -front), axis=1)
        eyes = m[:, 12:34].reshape((-1, 2, 11))
        self.lens = eyes[0, :, 7:11]
        if (not np.allclose(basis @ basis.transpose(0, 2, 1), np.eye(3), atol=.0004)
                or not np.allclose(np.linalg.norm(eyes[:, :, :4], axis=2), 1, atol=.0002)
                or np.any(self.lens[:, [0, 2]] >= self.lens[:, [1, 3]])
                or not np.allclose(eyes[:, :, 7:11], self.lens, atol=.0001)):
            raise ValueError('Inconsistent camera basis or lens')
        rot = np.array([quat(q).T for q in eyes[:, :, :4].reshape(-1, 4)]).reshape(-1, 2, 3, 3)
        self.axes = rot @ basis[:, None]
        self.origins = cam[:, None, :3] + eyes[:, :, 4:7] @ basis
        if (np.max(np.abs(self.origins.mean(axis=1)-self.observer)) > .003
                or not np.allclose(np.linalg.norm(self.origins[:, 0]-self.origins[:, 1], axis=1), .064, atol=.001)):
            raise ValueError('Mismatched eye origins or unsupported stereo rig')
        self.lag = np.degrees(np.arctan2(rot[:, 0, 2, 0], rot[:, 0, 2, 2]))
        self.yaw = np.degrees(np.arctan2(-self.axes[:, 0, 2, 0], -self.axes[:, 0, 2, 2]))
        pixel_file = path.with_suffix('.bin')
        if pixel_file.stat().st_size != len(m)*2*ROWS*COLS*4:
            raise ValueError('Expected paired depth samples for every frame')
        self.depth = np.fromfile(pixel_file, '<f4').reshape(len(m), 2, ROWS, COLS)
        if not np.isfinite(self.depth).all() or self.depth.min() < 0 or self.depth.max() > 1:
            raise ValueError('Invalid reverse depth')

    def window(self, skip=0., duration=np.inf):
        if not np.isfinite(skip) or skip < 0 or not duration > 0:
            raise ValueError('Need nonnegative warmup and positive duration')
        i = np.flatnonzero((self.ms >= self.ms[0]+skip) & (self.ms < self.ms[0]+skip+duration))
        if len(i) < 2:
            raise ValueError(f'Insufficient samples in {self.name}')
        return i

    def rays(self, eye, idx):
        left, right, down, up = self.lens[eye]
        # The headset can keep the same lens and swapchain while the
        # private depth surface changes size between two frames.
        uv = self.grid[idx]
        x = (left+(right-left)*self.x[uv])[:, None, :]
        y = (up+(down-up)*self.y[uv])[:, :, None]
        p = np.empty((len(idx), ROWS, COLS, 3))
        p[:, :, :, 0], p[:, :, :, 1], p[:, :, :, 2] = x, y, -1.
        return p.reshape(len(idx), -1, 3)


def closest(ref, test, r, t, tolerance):
    """Match at the same seat with each eye and both orientations in tolerance."""
    if (not np.isfinite(tolerance) or not 0 < tolerance <= 3
            or not np.allclose(ref.lens, test.lens, atol=.0001)):
        raise ValueError('Invalid angle tolerance or incompatible lenses')
    for a, b in ((ref.avatar, test.avatar), (ref.observer, test.observer)):
        if (np.max(np.linalg.norm(a[r]-a[r[0]], axis=1)) > .01
                or np.max(np.linalg.norm(b[t]-a[r[0]], axis=1)) > .01):
            raise ValueError('Use a stationary avatar and identical Fixed Mode seat')
    # trace(R1 R2^T) = 1+2*cos(angle). Use the worse eye.
    trace = np.minimum(*[np.einsum('ijk,ljk->il', test.axes[t, e], ref.axes[r, e])
                         for e in range(2)])
    lo = 1+2*np.cos(np.radians(tolerance))
    first = np.argmax(trace, axis=1)
    row = np.arange(len(t))
    trace[ref.scene[r][None, :] == ref.scene[r[first]][:, None]] = -10
    second = np.argmax(trace, axis=1)
    ok = trace[row, second] >= lo
    ids = r[np.stack((first, second), axis=1)]
    ok &= np.max(np.linalg.norm(test.origins[t, None]-ref.origins[ids], axis=3), axis=(1, 2)) < .004
    if not np.any(ok):
        raise ValueError('No matching pairs of distinct slow worlds')
    return t[ok], ids[ok]


def witness(ref, e, indices, rotation, rays):
    """Conservative upper bound on expected distance. Use infinity outside evidence."""
    p = rays @ rotation
    z = -p[:, :, 2]
    left, right, down, up = ref.lens[e]
    sx = (p[:, :, 0]/np.maximum(z, 1.e-6)-left)/(right-left)
    sy = (up-p[:, :, 1]/np.maximum(z, 1.e-6))/(up-down)
    # Locate actual pixel centres, including uneven row spacing at low resolution.
    grid = ref.grid[indices]
    x = np.empty(sx.shape, dtype=int)
    fy = np.empty_like(sy)
    for g in np.unique(grid):
        group = grid == g
        x[group] = np.searchsorted((ref.x[g, 1:]+ref.x[g, :-1])*.5, sx[group])
        fy[group] = np.interp(sy[group], ref.y[g], np.arange(ROWS))
    y = np.rint(fy).astype(int)
    # If looking between rows, both rows have to be solid.
    y2 = y + np.where(np.abs(fy-y) > .13, np.sign(fy-y), 0).astype(int)
    valid = ((z > 0) & (sx >= ref.x[grid, 1, None]) & (sx <= ref.x[grid, -2, None])
             & (sy >= ref.y[grid, 0, None]-.00001) & (sy <= ref.y[grid, -1, None]+.00001))
    d = ref.depth[indices, e]
    span = np.minimum(np.minimum(d[:, :, :-2], d[:, :, 1:-1]), d[:, :, 2:])
    x = np.clip(x-1, 0, COLS-3)
    i = np.arange(len(indices))[:, None]
    near = np.minimum(span[i, y, x], span[i, y2, x])
    return np.where(valid & (near >= NEAR/300), NEAR/(np.maximum(near, 1.e-7)*np.maximum(z, .01)), np.inf)


def measure(ref, test, r, t, tolerance=1.4):
    matched, pairs = closest(ref, test, r, t, tolerance)
    samples = np.empty((len(matched), 2, 3))
    for e in range(2):
        for k in range(0, len(matched), 32):
            j = slice(k, k+32)
            frames = matched[j]
            rays = test.rays(e, frames)
            bounds = []
            for refs in pairs[j].T:
                rotation = test.axes[frames, e] @ ref.axes[refs, e].transpose(0, 2, 1)
                bounds.append(witness(ref, e, refs, rotation, rays))
            far = np.maximum(*bounds)
            depth = test.depth[frames, e].reshape(len(frames), -1)
            known = np.isfinite(far)
            gap = known & (depth == 0)
            # A farther surface filling a hole can also pop, without showing sky.
            back = known & (depth > 0) & (depth < NEAR/np.maximum(1.25*far, far+1.5))
            for c, mask in enumerate((known, gap, back)):
                samples[j, e, c] = mask.mean(axis=1)*100
    if np.min(samples[:, :, 0].mean(axis=0)) <= 0:
        raise ValueError('No confirmed reference surfaces in at least one eye')
    return matched, samples


def longest(test, idx, over):
    """Span between observations, without interpolating across holes in recording."""
    frames = test.frame[idx[over]]
    ms = test.ms[idx[over]]
    if not len(ms):
        return 0.
    step = np.median(np.diff(test.frame))
    splits = np.flatnonzero((np.diff(frames) > step) | (np.diff(ms) >= 100))+1
    return max(seq[-1]-seq[0] for seq in np.split(ms, splits))


def edge_support(test, idx):
    """Angular opportunity only. Even a well-placed packet can lack the missing triangles."""
    def wrap(a):
        return (a+180) % 360-180

    delta = wrap(test.source_yaw[idx]-test.yaw[idx])
    slots = test.slots[idx]
    heading = slots[:, :, 0]*.01-180
    visible = (slots[:, :, 3] & 5) == 5
    toward_edge = -np.sign(delta[:, None])*wrap(heading-test.yaw[idx, None])
    eligible = visible & (toward_edge >= -8) & (toward_edge < 95) & (np.abs(delta[:, None]) > 2.)
    return delta, eligible.any(axis=1)


def report(ref, test, r, t, tolerance=1.4):
    idx, m = measure(ref, test, r, t, tolerance)
    print(f'{test.name}  {len(idx)}/{len(t)} poses matched  {len(np.unique(test.scene[idx]))} worlds  '
          f'camera yaw error p95 {np.percentile(np.abs(test.lag[idx]),95):.2f} deg')
    delta, supported = edge_support(test, idx)
    misses = (m[:, :, 1].mean(axis=1) > 1) & (np.abs(delta) > 2)
    print(f"  active history toward exposed edge on {supported[misses].sum()}/{misses.sum()} "
          f"pairs over 1% empty, {supported[np.abs(delta)>30].sum()}/{sum(np.abs(delta)>30)} over 30 deg lag")
    for e, label in enumerate(('L', 'R')):
        known, holes, farther = m[:, e].T
        p95, p99 = np.percentile(holes, (95, 99))
        j = idx[np.argmax(holes)]
        print(f'  {label} confirmed {known.mean():.2f}%  empty mean/p95/p99/max '
              f'{holes.mean():.2f}/{p95:.2f}/{p99:.2f}/{holes.max():.2f}%  '
              f'over 3% {sum(holes>3)}/{len(idx)} longest {longest(test, idx, holes>3):.1f} ms  '
              f'farther p95 {np.percentile(farther,95):.2f}%  '
              f'worst frame {test.frame[j]} yaw {test.yaw[j]:.1f} lag {test.lag[j]:.1f} deg')
    return idx, m


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('reference', type=Path, help='slow sight take, without extension')
    ap.add_argument('tests', type=Path, nargs='+')
    ap.add_argument('--skip-ms', type=float, default=0., help='exclude warmup in each test')
    ap.add_argument('--duration-ms', type=float, default=np.inf)
    ap.add_argument('--reference-skip-ms', type=float, default=0.)
    ap.add_argument('--angle', type=float, default=1.4)
    args = ap.parse_args()
    ref = Sight(args.reference)
    for path in args.tests:
        if path.resolve() == args.reference.resolve():
            raise ValueError('Use a separate slow pass for the control')
        test = Sight(path)
        report(ref, test, ref.window(args.reference_skip_ms), test.window(args.skip_ms, args.duration_ms), args.angle)


if __name__ == '__main__':
    main()
