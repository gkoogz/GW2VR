"""Estimate whether one refused, distinct wide view would fit alongside
the actual retained set. This does not simulate a different history or GPU.
Use paired format 3 sight and compact-history adoptions from the same launch.
"""

import argparse
from pathlib import Path
import numpy as np

MIB = 1 << 20
TIERS = (512, 768, 1024)


def offers_in_window(samples, offers, start, duration):
    if samples.ndim != 2 or samples.shape[1] != 104 or len(samples) < 2:
        raise ValueError("Expected format 3 sight rows")
    if not np.isfinite(samples).all() or not np.all(samples[:, 103] == 3) or not np.all(samples[:, 5] == 1):
        raise ValueError("Invalid sight rows")
    counts = samples[:, 51:103]
    if (np.any(counts < 0) or np.any(counts != np.floor(counts)) or
            np.any(np.diff(samples[:, 0]) <= 0) or np.any(np.diff(samples[:, 1]) <= 0)
            or np.any(np.diff(samples[:, 2]) < 0)):
        raise ValueError("Invalid counts or reset in sight recording")
    if (not len(offers) or np.any(offers['lost']) or np.any(np.diff(offers['scene']) <= 0)
            or any(not np.isfinite(offers[k]).all() for k in offers.dtype.names)):
        raise ValueError("Missing or unordered adoption records")
    elapsed = samples[:, 1] - samples[0, 1]
    if (not np.isfinite([start, duration]).all() or start < 0 or duration <= 0
            or start+duration > elapsed[-1]):
        raise ValueError("Invalid or incomplete interval")
    # A held stereo pair does not consume a second memory reservation.
    ids = np.flatnonzero((elapsed >= start) & (elapsed < start+duration)
                         & np.r_[False, np.diff(samples[:, 2]) > 0])
    rows = samples[ids]
    if not len(rows):
        raise ValueError("No new scenes in window")
    pos = np.searchsorted(offers['scene'], rows[:, 2])
    if np.any(pos == len(offers)):
        raise ValueError("Missing adoption")
    a = offers[pos]
    c = rows[:, 51:75]
    if (not np.all(a['scene'] == rows[:, 2]) or not np.all(a['eligible'] == c[:, 20])
            or np.any(a['start'] > rows[:, 1]) or np.any(rows[:, 1]-a['start'] > 500)):
        raise ValueError("Wrong recording or missing adoption")
    broad = ((rows[:, 78:103:4].astype(np.int64) & 3) == 1).sum(axis=1)
    if np.any(broad > 3) or np.any(c[:, 1]+c[:, 4] > 512*1024):
        raise ValueError("Expected baseline 512 MiB history")
    selected = ((a['distinct'] == 1) & (a['eligible'] > 0) & (a['admitted'] == 0)
                & (broad < 3) & (c[:, 0]+c[:, 19]+c[:, 20] <= 3840) & (c[:, 17] > 0))
    if not np.all(c[selected, 21] == 2):
        raise ValueError("Expected distinct wide offers")
    if np.any(a['shared'][selected] <= 0) or np.any(a['shared'][selected] > a['kept'][selected]):
        raise ValueError("Missing compact cost")
    # The two reported sizes are rounded down to KiB. Add their maximum
    # truncation. Only credit sharing with the active front. Further overlap
    # with saved angles would make the actual marginal cost smaller.
    need = ((c[:, 1]+c[:, 4])*1024 + 2046 + a['shared'])[selected] / MIB
    return len(rows), ids[selected], need


def measure(samples, offers, start, duration):
    count, _, need = offers_in_window(samples, offers, start, duration)
    return count, need


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('adoptions', type=Path)
    p.add_argument('sight', type=Path, nargs='+')
    p.add_argument('--skip-ms', type=float, default=950.)
    p.add_argument('--duration-ms', type=float, default=11850.)
    args = p.parse_args()
    a = np.genfromtxt(args.adoptions, names=True, delimiter=',', ndmin=1)
    print("take scenes candidates fit512 fit768 fit1024 p50_mib max_mib")
    for path in args.sight:
        n, need = measure(np.loadtxt(path, ndmin=2), a, args.skip_ms, args.duration_ms)
        cost = np.percentile(need, [50, 100]).round(2) if len(need) else ('-', '-')
        print(path.stem, n, len(need), *(int(np.sum(need <= cap)) for cap in TIERS), *cost)


if __name__ == '__main__':
    main()
