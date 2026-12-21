"""Locate abrupt changes at scene boundaries in a stationary, rotation-only trial.

Use with MeasureJitter's simulator inputs. This measures visible differences,
including legitimate animation, lighting changes and parallax. Inspect the
ranked locations in both eyes before attributing any event to culling.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from MeasureJitter import expected, frustum, load_trace


def align(image, transform):
    """Resample a lens on the reference rays, rejecting borders and rays behind the eye."""
    h, w = image.shape
    options = dict(flags=cv2.WARP_INVERSE_MAP | cv2.INTER_LINEAR,
                   borderMode=cv2.BORDER_CONSTANT, borderValue=0)
    fixed = cv2.warpPerspective(image, transform, (w, h), **options)
    valid = cv2.warpPerspective(np.full(image.shape, 255, np.uint8),
                                transform, (w, h), **options)
    y, x = np.ogrid[:h, :w]
    valid[transform[2, 0]*x + transform[2, 1]*y + transform[2, 2] <= 1e-7] = 0
    # Allow the Gaussian (2px) and neighborhood (6px) to see only real samples.
    interior = cv2.erode(valid, np.ones((17, 17), np.uint8),
                         borderType=cv2.BORDER_CONSTANT, borderValue=0)
    return cv2.GaussianBlur(fixed, (5, 5), 1.1), interior == 255


def change(old, new):
    a, first = old
    b, last = new
    valid = first & last
    score = cv2.blur(cv2.absdiff(a, b), (13, 13))
    score[~valid] = 0
    return score, valid


def regions(score, threshold):
    """Return pixel count, bounds and peak change for each connected region."""
    count, _, stats, _ = cv2.connectedComponentsWithStats((score >= threshold).astype('u1'))
    result = []
    for k in range(1, count):
        x, y, w, h, area = map(int, stats[k])
        if area >= 12:
            result.append((area, x, y, w, h, int(score[y:y+h, x:x+w].max())))
    return sorted(result, reverse=True)


def measure(directory, threshold=20, warmup=1200, every=False):
    if not 1 <= threshold <= 255 or not np.isfinite(warmup) or warmup < 0:
        raise ValueError("Invalid change threshold or warm-up")
    rows, lens, stream, dropped = load_trace(directory)
    h, w = stream['image'].shape[1:]
    # One common reference grid for event coordinates. No signal from
    # the game camera is used to cancel possible unintended movement.
    grid = frustum(lens[0], 0, w, h)
    zero = dict(yaw=0., pitch=0.)
    lookup = {(int(r['pair']), int(r['eye'])): r for r in stream}

    def fixed(i, eye):
        ray = frustum(lens[i], eye, w, h)
        return align(lookup[i, eye]['image'], expected(zero, rows[i], grid, ray))

    stats = []
    events = []
    gaps = 0
    prev = None
    for j in range(1, len(rows)):
        i = j-1
        fresh = int(rows['seq'][j] != rows['seq'][i])
        if rows['ms'][i] < warmup or (not fresh and not every):
            continue
        if any((k, eye) not in lookup for k in [i, j] for eye in [0, 1]):
            gaps += 1
            continue
        if prev is None or prev[0] != i:
            prev = i, [fixed(i, e) for e in (0, 1)]
        current = [fixed(j, e) for e in (0, 1)]
        eyes = [change(prev[1][e], current[e]) for e in (0, 1)]
        prev = j, current
        # The second eye can have small stereo disparity. Also report
        # each monocular mask, including asymmetric peripheral regions.
        a, b = eyes
        both = a[1] & b[1]
        common = np.minimum(a[0], cv2.dilate(b[0], np.ones((9, 9), np.uint8)))
        common[~both] = 0
        for label, (score, valid) in zip(['left', 'right', 'shared'], [a, b, (common, both)]):
            n = int(valid.sum())
            if not n:
                continue
            changes = int((score >= threshold).sum())
            components = regions(score, threshold)
            peak = components[0][0] if components else 0
            stats.append((label, n, changes, peak))
            for item in components:
                events.append((j, int(rows['seq'][j]), fresh, label, *item))
    if not stats:
        raise ValueError("No usable scene transitions in the selected interval")
    report = dict(grid_width=w, grid_height=h, threshold=threshold, warmup_ms=warmup,
                  all_pairs=every, samples=len(rows), dropped=dropped, incomplete=gaps,
                  desk_span_deg=round(float(np.degrees(np.ptp(np.unwrap(rows['desk'])))), 5))
    for label in ['left', 'right', 'shared']:
        data = [s[1:] for s in stats if s[0] == label]
        if not data:
            continue
        n, changed, largest = np.array(data).T
        report[label] = dict(transitions=len(n), tested=int(n.sum()), changed=int(changed.sum()),
                             percent=round(100*float(changed.sum())/int(n.sum()), 5),
                             largest=int(largest.max()), over_1000=int((largest > 1000).sum()))
    events.sort(key=lambda v: -v[4])
    return report, events


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('take', type=Path)
    parser.add_argument('--threshold', type=int, default=20)
    parser.add_argument('--warmup', type=float, default=1200, help='Milliseconds to skip')
    parser.add_argument('--every', action='store_true', help='Include consecutive replays of the same scene')
    parser.add_argument('--events', type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(2)
    summary, ranked = measure(args.take, args.threshold, args.warmup, args.every)
    if args.events:
        with args.events.open('w', encoding='utf8') as f:
            print('pair scene fresh eye pixels x y width height peak'.replace(' ', '\t'), file=f)
            for event in ranked:
                print(*event, sep='\t', file=f)
    print(json.dumps(summary, indent=2))
