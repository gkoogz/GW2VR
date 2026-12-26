"""Compare turns from the same seat under an equal mix of directions.

Default strata are heading, turn direction and actual eye dimensions.
Optional signed camera-lag strata isolate coverage at comparable lag.
Do not use lag balancing alone to evaluate a change to the controller:
it removes one of the main ways better steering might help.
"""
from argparse import ArgumentParser
from pathlib import Path
import numpy as np
from turn_visibility import Sight, measure, edge_support

# Column order for samples(). Angles in degrees. Depth columns in percent.
YAW, RATE, WIDTH, HEIGHT, LAG, GAP, FAR, EDGE = range(8)


def samples(reference, test, skip, length):
    idx, m = measure(reference, test, reference.window(), test.window(skip, length))
    delta, support = edge_support(test, idx)
    speed = np.degrees(np.gradient(np.unwrap(np.radians(test.yaw)), test.ms*.001))[idx]
    return np.column_stack((test.yaw[idx], speed, test.sizes[test.grid[idx]], delta,
                            m[:, :, 1].mean(axis=1), m[:, :, 2].mean(axis=1), support))


def strata(rows, sector=10., lag=None, speed=None):
    if (rows.ndim != 2 or rows.shape[1] != 8 or not np.isfinite(rows).all() or
            not len(rows) or np.any(rows[:, [WIDTH, HEIGHT]] <= 0)):
        raise ValueError('Expected finite rows with positive eye dimensions')
    if not .1 <= sector <= 180 or not np.isclose(360/sector, round(360/sector)):
        raise ValueError('Heading sectors must divide a circle')
    # Keep directions separate even near reversal. Never collapse the
    # dimensions, including during adaptive resolution changes.
    parts = [np.floor((rows[:, YAW] % 360)/sector), np.sign(rows[:, RATE]),
             rows[:, WIDTH], rows[:, HEIGHT]]
    if lag is not None:
        if not .1 <= lag <= 180:
            raise ValueError('Invalid lag step')
        parts.append(np.floor(rows[:, LAG]/lag))
    if speed is not None:
        if not 1 <= speed <= 1000:
            raise ValueError('Invalid speed step')
        parts.append(np.floor(np.abs(rows[:, RATE])/speed))
    return np.column_stack(parts)


def balance(a, b, **options):
    """All observations in a stratum share its smaller count equally."""
    bins = np.vstack((strata(a, **options), strata(b, **options)))
    _, key = np.unique(bins, axis=0, return_inverse=True)
    ka, kb = np.split(key.reshape(-1), [len(a)])
    width = int(key.max()) + 1
    na, nb = np.bincount(ka, minlength=width), np.bincount(kb, minlength=width)
    common = np.minimum(na, nb)
    if not common.any():
        raise ValueError('No common heading, direction, dimensions and optional strata')
    return (common[ka]/na[ka], common[kb]/nb[kb], int(common.sum()), int(np.count_nonzero(common)))


def summarize(x, weights):
    gap, far = x[:, GAP], x[:, FAR]
    items = dict(gap=gap, farther=far, either=gap+far, lag=np.abs(x[:, LAG]),
                 speed=np.abs(x[:, RATE]), edge=100*x[:, EDGE], width=x[:, WIDTH],
                 above1=100*(gap>1), above3=100*(gap>3))
    return {k: float(np.average(v, weights=weights)) for k, v in items.items()}


def main():
    ap = ArgumentParser(description=__doc__)
    ap.add_argument('reference', type=Path)
    ap.add_argument('--a', nargs='+', required=True, type=Path)
    ap.add_argument('--b', nargs='+', required=True, type=Path)
    ap.add_argument('--skip-ms', type=float, default=0.)
    ap.add_argument('--duration-ms', type=float, required=True)
    ap.add_argument('--sector', type=float, default=10.)
    ap.add_argument('--lag', type=float)
    ap.add_argument('--speed', type=float)
    args = ap.parse_args()
    names = [p.resolve() for p in [*args.a, *args.b, args.reference]]
    if len(set(names)) != len(names) or not args.skip_ms>=0 or not args.duration_ms>0:
        ap.error('Expected independent takes and a positive time window')
    reference = Sight(args.reference)

    def collect(paths):
        return np.vstack([samples(reference, Sight(p), args.skip_ms, args.duration_ms) for p in paths])

    a, b = collect(args.a), collect(args.b)
    wa, wb, matched, bins = balance(a, b, sector=args.sector, lag=args.lag, speed=args.speed)
    print(f'Common mass {matched} of {len(a)} and {len(b)} observations across {bins} strata')
    for tag, x, weights in [('A', a, wa), ('B', b, wb)]:
        print(tag, *(f'{k}={v:.3f}' for k,v in summarize(x, weights).items()))


if __name__ == '__main__':
    main()
