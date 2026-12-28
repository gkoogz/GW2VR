"""Measure residual image motion during a simulator-only rotation trial.

Use the optional OpenCV Python bindings and NumPy. Run with the path to
series/01 of a motion-check + gentle + steady-images + physical take.
This measures the actual finished eye images before a real compositor.
It does not measure the headset's optics, timewarp or network transport.
"""
from pathlib import Path
import argparse
import json
import struct

import cv2
import numpy as np

from MeasureStability import basis


def images(path):
    size = path.stat().st_size
    with path.open("rb") as f:
        if size < 16:
            raise ValueError("Truncated image trace")
        version, w, h, skipped = struct.unpack("<4I", f.read(16))
    if (version != 0x31525647 or not 32 <= w <= 768 or not 32 <= h <= 768
            or (size-16) % (12+w*h) or not 1 <= (size-16)//(12+w*h) <= 2400):
        raise ValueError("Bad image dimensions, format or length")
    fmt = np.dtype([("pair", "<u4"), ("eye", "<u4"), ("seq", "<u4"),
                    ("image", "u1", (h, w))])
    return np.memmap(path, dtype=fmt, mode="r", offset=16), skipped


def frustum(row, eye, w, h):
    # Column pixel -> unit-depth ray in a right handed eye.
    p = 'lr'[eye]
    l, r, d, u = [float(row[p+k]) for k in 'lrdu']
    if not np.isfinite([l, r, d, u]).all() or not (l < 0 < r and d < 0 < u):
        raise ValueError("Bad asymmetric frustum")
    dx, dy = (r-l)/w, (d-u)/h
    return np.array([[dx, 0, l+.5*dx], [0, dy, u+.5*dy], [0, 0, -1]])


def projected(m, p):
    h = p @ m[:2, :2].T + m[:2, 2]
    z = p @ m[2:3, :2].T + m[2, 2]
    return np.divide(h, z, out=np.full_like(h, np.nan), where=z > 1e-7)


def expected(first, second, ray, ray_next):
    # Use the simulated headset angles alone. An unintended step from
    # the game or a moving desk origin must register as an image error.
    rot = basis(np.array([first['yaw'], second['yaw']]),
                np.array([first['pitch'], second['pitch']]))
    return np.linalg.solve(ray_next, rot[1] @ rot[0].T @ ray)


def motion(a, b, transform, limit=450):
    """Track corners forward and backward, initialized from the XR rays."""
    h, w = a.shape
    p = cv2.goodFeaturesToTrack(a, limit, .005, 12, blockSize=5)
    if p is None:
        return np.empty((0, 4))
    p = p.reshape(-1, 2)
    pred = projected(transform, p).astype(np.float32)
    use = ((p > 12) & (pred > 12) & (p < [w-13, h-13]) &
           (pred < [w-13, h-13])).all(axis=1)
    if not use.any():
        return np.empty((0, 4))
    p, pred = p[use], pred[use]
    options = dict(winSize=(15, 15), maxLevel=2, flags=cv2.OPTFLOW_USE_INITIAL_FLOW,
                   criteria=(cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 18, .01))
    q, ok, err = cv2.calcOpticalFlowPyrLK(a, b, p, pred.copy(), **options)
    back, ok2, _ = cv2.calcOpticalFlowPyrLK(b, a, q, p.copy(), **options)
    good = ((ok & ok2).ravel() != 0) & (err.ravel() < 20)
    good &= (np.linalg.norm(back-p, axis=1) < .55)
    return np.column_stack((p, (q-pred)*4))[good]


def turn(a, b):
    return (b-a+np.pi) % (2*np.pi) - np.pi


def load_views(directory):
    """Validate paired camera logs without requiring the optional image stream."""
    pairs, lens = [np.atleast_1d(np.genfromtxt(directory / name, names=True))
                   for name in ('pairs.tsv', 'frusta.tsv')]
    if (len(pairs) != len(lens) or len(pairs) < 2 or
            not np.array_equal(pairs['seq'], lens['seq']) or
            not np.array_equal(pairs['tick'], lens['tick']) or
            not np.all(np.diff(pairs['ms']) > 0) or
            any(not np.isfinite(pairs[field]).all()
                for field in ('ms', 'seq', 'tick', 'yaw', 'pitch', 'desk', 'cy'))):
        raise ValueError("Mismatched or invalid pose and frustum logs")
    return pairs, lens


def load_trace(directory):
    pairs, lens = load_views(directory)
    stream, skipped = images(directory/'steady.bin')
    if (np.any(stream['eye'] > 1) or np.any(stream['pair'] >= len(pairs)) or
            not np.all(pairs['seq'][stream['pair']] == stream['seq'])):
        raise ValueError("Mismatched pair in image trace")
    for eye in (0, 1):
        index = stream['pair'][stream['eye'] == eye].astype(np.int64)
        if np.any(np.diff(index) <= 0):
            raise ValueError("Out-of-order images")
    return pairs, lens, stream, skipped


def measure(directory):
    pairs, lens, stream, skipped = load_trace(directory)
    h, w = stream['image'].shape[1:]
    records = []
    previous = [None, None]
    low_texture = 0
    for sample in stream:
        eye = int(sample['eye'])
        j = int(sample['pair'])
        old = previous[eye]
        previous[eye] = sample
        if old is None:
            continue
        i = int(old['pair'])
        if j != i+1 or pairs['ms'][i] < 500:
            continue
        src, dst = pairs[i], pairs[j]
        ray, out = frustum(lens[i], eye, w, h), frustum(lens[j], eye, w, h)
        m = expected(src, dst, ray, out)
        flow = motion(old['image'], sample['image'], m)
        if len(flow) < 24:
            low_texture += 1
            continue
        residual = flow[:, 2:]
        centre = np.median(residual, axis=0)
        mag = np.linalg.norm(residual, axis=1)
        records.append((j, eye, int(src['seq'] != dst['seq']), len(flow), *centre,
                        np.linalg.norm(centre), *np.percentile(mag, [50, 90, 98]),
                        float(np.mean(mag > 2)), turn(src['yaw'], dst['yaw']),
                        turn(src['cy'], dst['cy']), turn(src['pitch'], dst['pitch'])))
    if not records:
        raise ValueError("No usable image tracks")
    data = np.array(records)
    result = dict(pairs=len(pairs), images=len(stream), dropped=skipped,
                  unavailable=2*len(pairs)-len(stream), low_texture=low_texture,
                  tracked=len(data), warmup_ms=500, quantiles=[50, 95, 99, 100],
                  time_s=round(float(np.ptp(pairs['ms'])/1000), 3),
                  desk_span_deg=round(float(np.degrees(np.ptp(np.unwrap(pairs['desk'])))), 5))
    for label, mask in [('all', np.ones(len(data), dtype=bool)),
                        ('base', data[:, 2] == 1), ('reuse', data[:, 2] == 0),
                        ('still', np.hypot(data[:, 11], data[:, 13]) < 1e-5)]:
        samples = data[mask]
        if not len(samples):
            continue
        worst = samples[np.argmax(samples[:, 6])]
        idx = int(worst[0])
        stats = dict(transitions=len(samples), over_one_px=int((samples[:, 6] > 1).sum()),
                     peak=dict(pair=idx, eye=int(worst[1]), scene=int(pairs['seq'][idx])))
        for title, k in [('common_px', 6), ('point_median_px', 7),
                         ('point_p90_px', 8), ('point_p98_px', 9), ('share_over2', 10)]:
            stats[title] = np.percentile(samples[:, k], result['quantiles']).round(4).tolist()
        result[label] = stats
    return result, data


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('take', type=Path)
    parser.add_argument('--tsv', type=Path)
    parser.add_argument('--max-slide-px', type=float,
                        help='Fail for excessive shared drift, missing images or untracked transitions')
    args = parser.parse_args()
    cv2.setNumThreads(3)
    summary, data = measure(args.take)
    if args.tsv:
        np.savetxt(args.tsv, data, fmt='%.8g', comments='', delimiter='\t',
                   header='pair\teye\tbase\tn\tdx\tdy\tcommon\tmedian\tp90\tp98\tover2\tyaw\tcamera\tpitch')
    print(json.dumps(summary, indent=2))
    if args.max_slide_px is not None and (
            not np.isfinite(args.max_slide_px) or args.max_slide_px <= 0 or
            summary['unavailable'] or summary['low_texture'] or summary['dropped'] or
            data[:, 6].max() > args.max_slide_px):
        raise SystemExit("Unmeasured or excessive motion. Inspect the individual transitions.")
