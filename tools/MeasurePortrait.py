"""Check for relief inside a head-level character preview, without saving images.

Use full-size panel rows from one draw list, before the UI and curved sheet.
A stereo pair is necessary but two copies of a flat picture could also have
a horizontal offset. Look for multiple offsets on the model itself. This is
a regression check on centered recordings, not a metric for headset comfort.
"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np


def load_rgb(path):
    # FrameHost emits an uncompressed P6 file with this exact header.
    with path.open('rb') as f:
        if f.readline(8) != b'P6\n':
            raise ValueError('Expected a raw panel image')
        w, h = map(int, f.readline(32).split())
        if not (128 <= w <= 4096 and 128 <= h <= 2304 and f.readline(8) == b'255\n'):
            raise ValueError('Invalid panel dimensions or encoding')
        pixels = np.fromfile(f, dtype=np.uint8, count=w*h*3+1)
        if pixels.size != w*h*3:
            raise ValueError('Incomplete or oversized panel image')
        return pixels.reshape(h, w, 3)


def well_defined(gray, points):
    """Require contrast along two axes, independent of measured disparity."""
    # A long diagonal edge can slide several pixels along its tangent and
    # still give a good forward/backward match. Reject an ill-conditioned
    # patch using only the source image, before reading the measured motion.
    keep = np.zeros(len(points), dtype=bool)
    for i, (x, y) in enumerate(points[:, 0].astype(int)):
        if min(x, y, gray.shape[1]-1-x, gray.shape[0]-1-y) < 8:
            continue
        patch = gray[y-8:y+9, x-8:x+9]
        dx = cv2.Sobel(patch, cv2.CV_32F, 1, 0)[1:-1, 1:-1].ravel()
        dy = cv2.Sobel(patch, cv2.CV_32F, 0, 1)[1:-1, 1:-1].ravel()
        a, b, d = float(dx @ dx), float(dx @ dy), float(dy @ dy)
        # Smaller eigenvalue >= 1/10 of the larger one.
        keep[i] = a+d > 0 and 121*(a*d-b*b) >= 10*(a+d)**2
    return keep


def footprint(art, left, right, neutral):
    """Look for a missing component, allowing for lateral parallax and AA.

    A composited central edge can differ slightly from either eye. Require a
    region of strong central contrast with no nearby evidence in that eye.
    Results are triage. A genuine occlusion can hide a part from just one eye.
    """
    if neutral.shape != art.shape:
        raise ValueError('Pre-menu reference has a different size')
    h = art.shape[0]
    center = (cv2.absdiff(art, neutral).max(2) >= 28).astype(np.uint8)
    inside = cv2.erode(center, np.ones((3, 3), np.uint8))
    radius = max(4, round(.0125*h))
    area = dict(center_pixels=int(inside.sum()))
    for label, image in (('left', left), ('right', right)):
        ink = (cv2.absdiff(art, image).max(2) >= 9).astype(np.uint8)
        # Only a little vertical tolerance for a level stereo pair.
        nearby = cv2.dilate(ink, np.ones((5, 2*radius+1), np.uint8))
        lost = inside & (1-nearby)
        count, _, stats, _ = cv2.connectedComponentsWithStats(lost)
        largest = 0 if count < 2 else int(stats[1:, cv2.CC_STAT_AREA].max())
        area[label] = dict(unmatched=int(lost.sum()), largest_island=largest)
    return area


def measure(art, left, right, neutral=None):
    if art.shape != left.shape or left.shape != right.shape:
        raise ValueError('Rows must be from the same draw list')
    h, w = art.shape[:2]
    # Only compare the part of the image painted after the last scenery
    # layer. Exclude its edge to avoid matching background through gaps.
    side = max(3, 2*(h//250)+1)
    kernel = np.ones((side, side), np.uint8)

    def mask(eye):
        ink = (cv2.absdiff(eye, art).max(2) >= 14).astype(np.uint8)
        return cv2.erode(ink, kernel)

    changed = cv2.absdiff(left, right).max(2) >= 5
    margin = w//10
    out = dict(changed=int(changed.sum()),
               outer_changed=int(changed[:, :margin].sum() + changed[:, -margin:].sum()),
               matched=0, relief=False)
    if neutral is not None:
        out['coverage'] = footprint(art, left, right, neutral)
    if not out['changed']:
        return out
    a, b = (cv2.cvtColor(im, cv2.COLOR_RGB2GRAY) for im in (left, right))
    points = cv2.goodFeaturesToTrack(a, maxCorners=1800, qualityLevel=.005,
                                     minDistance=max(3, h//260), mask=mask(left))
    if points is None:
        return out
    stable = well_defined(a, points)
    # Check both directions. The contour exposed to just one eye cannot
    # prove the depth of a surface that should be common to both.
    cfg = dict(winSize=(15, 15), maxLevel=3, criteria=(3, 40, .002))
    other, ok, error = cv2.calcOpticalFlowPyrLK(a, b, points, None, **cfg)
    again, valid, _ = cv2.calcOpticalFlowPyrLK(b, a, other, None, **cfg)
    delta = points[:, 0] - other[:, 0]
    x, y = np.rint(other[:, 0]).astype(int).T
    keep = (ok[:, 0] == 1) & (valid[:, 0] == 1) & (error[:, 0] < 8)
    keep &= np.linalg.norm(points[:, 0] - again[:, 0], axis=1) < .4
    keep &= (x >= 0) & (x < w) & (y >= 0) & (y < h)
    keep &= mask(right)[np.clip(y, 0, h-1), np.clip(x, 0, w-1)] != 0
    out['candidates'] = int(keep.sum())
    if keep.any():
        out['all_vertical_p90_px'] = round(float(np.percentile(abs(delta[keep, 1]), 90)), 3)
    dx, dy = delta[stable & keep].T
    out['matched'] = len(dx)
    if len(dx) < 32:
        return out
    lo, mid, hi = np.percentile(dx, (10, 50, 90))
    vertical = np.percentile(abs(dy), 90)
    out.update(horizontal_p10_p50_p90_px=[round(float(d), 3) for d in (lo, mid, hi)],
               vertical_p90_px=round(float(vertical), 3),
               relief=bool(hi-lo > max(.6, h/1440) and vertical < .5))
    return out


def main():
    arg = argparse.ArgumentParser(description=__doc__)
    arg.add_argument('directory', type=Path)
    arg.add_argument('sample', type=int, help='panel request number, not the XR sample number')
    args = arg.parse_args()
    if not 1 <= args.sample <= 99:
        arg.error('Expected a two-digit request in 01..99')
    cv2.setNumThreads(1)
    try:
        result = measure(*(load_rgb(args.directory / f'p{args.sample:02}-9900{row}.ppm')
                           for row in (2, 3, 5, 4)))
    except (OSError, ValueError) as exc:
        arg.error(str(exc))
    print(json.dumps(result, indent=2))
    return 0 if result['relief'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
