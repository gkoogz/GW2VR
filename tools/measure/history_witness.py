"""Look for previously solid rays among rejected wide offers.

A depth sample may belong to a moving actor or to another historical
direction. It does not identify a draw. Require a pair of independent
slow references, both eye samples and a recent observation before calling
a change an opportunity. No simulated pixels are added to the recording.
"""
import argparse
from pathlib import Path
import numpy as np

from history_pressure import offers_in_window
from turn_visibility import Sight, closest, witness, ROWS, COLS


def comparison_rows(samples, ids, need, cap):
    # Require the immediately preceding scene.
    if cap not in (768, 1024):
        raise ValueError('Unsupported expansion')
    camera = samples[:, 34:45]
    before, after = camera[ids-1], camera[ids]
    distance = np.linalg.norm(after[:, :3] - before[:, :3], axis=1)
    dot = (before[:, 3:6] * after[:, 3:6]).sum(axis=1)
    return ids[(need > 512) & (need <= cap)
               & (samples[ids, 2] == samples[ids-1, 2]+1)
               & ((samples[ids, 1]-samples[ids-1, 1]) < 100)
               & ((distance >= 1.) | (dot <= .819153))]



def returns(test, samples, offers, ids, need, cap, end, require_room=True):
    """Pair a departing view with its first return in the opposite direction.

    This is an observed cost check, not a simulation. A different set of
    retained directions changes the next offers. The planner can choose
    a different packet even if enough resources are available.
    """
    if cap not in (768, 1024):
        raise ValueError('Unsupported expansion')
    cost = (samples[:, 52] + samples[:, 55]) * 1024 + 2046
    records = samples[:, 51] + samples[:, 70]
    full = ((test.slots[:, :, 3] & 3) == 1).sum(axis=1) >= 3
    camera = samples[:, 34:45]
    step = np.gradient(np.unwrap(np.radians(test.yaw)))
    chosen = {}
    for i, size in zip(ids, need):
        prev = i-1
        if (not 512 < size <= cap or test.scene[i] != test.scene[prev]+1
                or test.ms[i]-test.ms[prev] >= 100):
            continue
        # Require at least 15 degrees looking away and then a return to
        # the same head direction. Keep only the first return pass.
        future = np.arange(i, end)
        if not len(future):
            continue
        diff = np.abs((test.yaw[future]-test.yaw[prev]+180.) % 360.-180.)
        hit = np.flatnonzero((step[future]*step[prev] < 0) & (diff < 1.4)
                             & (np.maximum.accumulate(diff) >= 15.)
                             & (test.ms[future]-test.ms[prev] <= 12000.))
        if not len(hit):
            continue
        block = np.split(hit, np.flatnonzero(np.diff(hit)>1)+1)[0]
        j = future[block[np.argmin(diff[block])]]
        if (np.linalg.norm(camera[prev, :3]-camera[j, :3]) < 1.
                and camera[prev, 3:6] @ camera[j, 3:6] > .819153):
            continue
        if require_room:
            a = offers[np.searchsorted(offers['scene'], test.scene[i])]
            path = slice(i, j+1)
            # Do not assume subsequent frames get a sharing discount.
            if (np.any(full[path]) or np.max(cost[path])+a['kept'] > cap*(1 << 20)
                    or np.max(records[path])+a['eligible'] > 3840
                    or np.max(np.diff(test.ms[prev:j+1])) >= 100):
                continue
        # Never count the same return frame twice.
        chosen[j] = prev
    current = np.asarray(sorted(chosen), dtype=int)
    return current, np.array([chosen[k] for k in current], dtype=int)


def compare(test, refs, ids, old, tolerance=1.4):
    if not len(ids):
        return np.empty(0, dtype=int), np.empty((0, 2, 2), dtype=int)
    if len(refs) != 2 or refs[0] is refs[1]:
        raise ValueError('Use two slow recordings')
    matches = []
    for ref in refs:
        matched, indices = closest(ref, test, ref.window(), ids, tolerance)
        matches.append((matched, indices))
    shared = np.intersect1d(*[m[0] for m in matches])
    # Limit translation to 5 mm in either eye for the rotation-only lookup.
    delta = test.origins[shared]-test.origins[old[np.searchsorted(ids, shared)]]
    shared = shared[np.max(np.linalg.norm(delta, axis=2), axis=1) <= .005]
    counts = np.zeros((len(shared), 2, 2), dtype=int)
    for e in range(2):
        for k in range(0, len(shared), 24):
            part = slice(k, k+24)
            frames = shared[part]
            rays = test.rays(e, frames)

            def solid(ref, rows):
                rot = test.axes[frames, e] @ ref.axes[rows, e].transpose(0, 2, 1)
                far = witness(ref, e, rows, rot, rays)
                return np.isfinite(far)

            missing = test.depth[frames, e].reshape(len(frames), -1) == 0
            for ref, (matched, indices) in zip(refs, matches):
                for rows in indices[np.searchsorted(matched, frames)].T:
                    missing &= solid(ref, rows)
            prior = missing & solid(test, old[np.searchsorted(ids, frames)])
            for c, mask in enumerate((missing, prior)):
                counts[part, e, c] = mask.sum(axis=1)
    return shared, counts


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('adoptions', type=Path)
    ap.add_argument('ref1', type=Path)
    ap.add_argument('ref2', type=Path)
    ap.add_argument('tests', type=Path, nargs='+')
    ap.add_argument('--cap', type=int, choices=(768, 1024), default=768)
    ap.add_argument('--skip-ms', type=float, default=950.)
    ap.add_argument('--duration-ms', type=float, default=11850.)
    ap.add_argument('--when', choices=('next', 'return', 'return-open'), default='next')
    args = ap.parse_args()
    if args.ref1.with_suffix('.bin').samefile(args.ref2.with_suffix('.bin')):
        ap.error('use different slow recordings')
    refs = [Sight(path) for path in (args.ref1, args.ref2)]
    a = np.genfromtxt(args.adoptions, names=True, delimiter=',', ndmin=1)
    print('take scenes offered eligible matched both_over_0.1% both_over_1% gap_samples prior_solid')
    for path in args.tests:
        if any(path.with_suffix('.bin').samefile(ref.with_suffix('.bin')) for ref in (args.ref1, args.ref2)):
            ap.error('use a test distinct from the slow recordings')
        data = np.loadtxt(path.with_suffix('.txt'), ndmin=2)
        total, ids, cost = offers_in_window(data, a, args.skip_ms, args.duration_ms)
        test = Sight(path)
        if args.when == 'next':
            eligible = comparison_rows(data, ids, cost, args.cap)
            old = eligible-1
        else:
            end = np.searchsorted(test.ms-test.ms[0], args.skip_ms+args.duration_ms)
            eligible, old = returns(test, data, a, ids, cost, args.cap, end, args.when == 'return')
        matched, evidence = compare(test, refs, eligible, old)
        percent = evidence[:, :, 1].min(axis=1)*100./(ROWS*COLS)
        print(path.stem, total, len(ids), len(eligible), len(matched), sum(percent > .1), sum(percent > 1.),
              evidence[:, :, 0].sum(), evidence[:, :, 1].sum())


if __name__ == '__main__':
    main()
