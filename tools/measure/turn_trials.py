"""Compare named fast turns with an independent slow turn at the same seat.

Use format 3 sight recordings, plus pairs.csv from the same session. Report
each trial separately, in the supplied order. An active edge view is only
an opportunity to draw. It does not imply the geometry was there.
"""
from argparse import ArgumentParser
from pathlib import Path
import csv
import sys
import numpy as np
from turn_visibility import Sight, measure, edge_support, longest


def load_pairs(file):
    required = 'frame scene generation age width end lost'.split()
    p = np.genfromtxt(file, delimiter=',', names=True, usecols=required, ndmin=1)
    if (len(p) < 2 or not all(np.isfinite(p[k]).all() for k in required) or
            np.any(p['age'] < 0) or np.any(p['width'] <= 0) or np.any(p['lost']) or
            np.any(np.diff(p['frame']) <= 0) or np.any(np.diff(p['end']) <= 0)):
        raise ValueError('Missing, out-of-order or invalid pair records')
    return p


def join(p, take, idx):
    """All pairs in the timed window, including those between sparse depth samples."""
    frames = take.frame[idx]
    left = np.searchsorted(p['frame'], frames[0])
    q = p[left:left+int(frames[-1]-frames[0]+1)]
    if (len(q) <= frames[-1]-frames[0] or np.any(np.diff(q['frame']) != 1)
            or np.ptp(q['generation']) != 0):
        raise ValueError(f'Incomplete timing window or map change in {take.name}')
    exact = q[frames-frames[0]]
    # Sight timestamps precede pair counters on the same clock. Allow
    # thread preemption, but reject unrelated launches reusing frame ids.
    skew = exact['end']-take.ms[idx]
    if (np.any(exact['frame'] != frames) or np.any(exact['scene'] != take.scene[idx])
            or np.any(exact['width'] != take.sizes[take.grid[idx], 0])
            or np.any(skew < -.002) or np.any(skew > 10)):
        raise ValueError(f'Mismatched session, clock, scene or resolution for {take.name}')
    return q


def trial(pairs, ref, take, skip=0., duration=np.inf, tolerance=1.4):
    window = take.window(skip, duration)
    if take is ref:
        raise ValueError('Use an independent slow turn for the control')
    if np.isfinite(duration) and take.ms[-1]-take.ms[0]+np.median(np.diff(take.ms)) < skip+duration:
        raise ValueError(f'Incomplete turn recording in {take.name}')
    q = join(pairs, take, window)
    idx, m = measure(ref, take, ref.window(), window, tolerance)
    delta, support = edge_support(take, idx)
    gap = m[:, :, 1].mean(axis=1)
    far = m[:, :, 2].mean(axis=1)
    lagged = np.abs(delta) > 30
    missed = (gap > 1) & (np.abs(delta) > 2)
    ms = np.diff(q['end'])
    seconds = ms.sum()*.001
    changed = np.count_nonzero(np.diff(q['scene']))
    p95 = lambda x: np.percentile(x, 95)
    return dict(
        take=take.name, samples=len(window), matched=len(idx), seconds=seconds,
        pairs_s=len(ms)/seconds, worlds_s=changed/seconds,
        age_ms=np.mean(q['age']), age95_ms=p95(q['age']),
        step95_ms=p95(ms), step99_ms=np.percentile(ms, 99),
        over22_pct=np.mean(ms>1000/45)*100, min_px=q['width'].min(),
        mean_px=q['width'].mean(), max_px=q['width'].max(),
        confirmed_pct=m[:, :, 0].mean(), gap_pct=gap.mean(), gap95_pct=p95(gap),
        gap99_pct=np.percentile(gap, 99), L95_pct=p95(m[:, 0, 1]), R95_pct=p95(m[:, 1, 1]),
        farther_pct=far.mean(), farther95_pct=p95(far), either_pct=(gap+far).mean(),
        over3_ms=longest(take, idx, gap>3),
        worst=int(take.frame[idx[np.argmax(gap)]]), yaw95_deg=p95(np.abs(delta)),
        missed=np.count_nonzero(missed), supported_miss=np.count_nonzero(missed & support),
        lagged=np.count_nonzero(lagged), supported_lag=np.count_nonzero(lagged & support),
        charged_MiB=(take.counts[idx, 1]+take.counts[idx, 4]).mean()/1024,
        replay_draws=take.counts[idx, 3].mean())


def main():
    ap = ArgumentParser(description=__doc__)
    ap.add_argument('pairs', type=Path, help='pairs.csv from the same rig session')
    ap.add_argument('reference', type=Path, help='slow sight capture stem')
    ap.add_argument('tests', type=Path, nargs='+', help='capture stems, no extensions')
    ap.add_argument('--skip-ms', type=float, default=0.)
    ap.add_argument('--duration-ms', type=float, default=np.inf)
    ap.add_argument('--angle', type=float, default=1.4)
    args = ap.parse_args()
    p, ref = load_pairs(args.pairs), Sight(args.reference)
    if len({a.resolve() for a in [args.reference]+args.tests}) <= len(args.tests):
        ap.error('Use separate recordings for every trial and the reference')
    rows = [trial(p, ref, Sight(t), args.skip_ms, args.duration_ms, args.angle) for t in args.tests]
    out = csv.DictWriter(sys.stdout, fieldnames=rows[0].keys(), lineterminator='\n')
    out.writeheader()
    for row in rows:
        out.writerow({k: round(v, 4) if isinstance(v, (float, np.floating)) else v for k, v in row.items()})


if __name__ == '__main__':
    main()
