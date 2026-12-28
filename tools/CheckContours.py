"""Compare two stationary poses of a StudyWorld incident replay.

Classify points by the eye material and depth BEFORE any repair. Report
changes on those points, even when a repair altered their depth. This
avoids silently dropping the exact pixels a new repair policy affects.
These are two instants, possibly seconds apart. For the frequency of
flashes in consecutive updates use MeasureFlicker on the original take.
To isolate the edge pass use --smooth with EdgeSmoothTests and specify
--guide for each variant that consumes the resolved depth. Both scores
use the original eye material and depth to choose the sample population.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
from StudyWorld import data_folder

import numpy as np
from CompareMotion import Frame, common_cases
from CompareWorld import camera, image


def still(a, b):
    aa, ax = camera(a.c)
    ba, bx = camera(b.c)
    if (a.eye.shape != b.eye.shape or a.e[2] == b.e[2] or
            np.max(abs(ax-bx)) > .0005 or np.max(abs(aa-ba)) > 2.e-5 or
            np.max(abs(a.e[3:8]-b.e[3:8])) > 2.e-5 or
            np.max(abs(a.e[10:21]-b.e[10:21])) > 2.e-5):
        raise ValueError("Use two different updates with the same camera and eye")


def delta(a, b):
    return np.abs(a.astype(np.int16)-b.astype(np.int16)).max(axis=-1)


def compare(a, b, region, near, far):
    still(a, b)
    x, y, right, bottom = region
    if not (0 <= x < right <= a.w and 0 <= y < bottom <= a.h and 0 < near < far):
        raise ValueError("Invalid crop or depth range")
    cut = np.s_[y:bottom, x:right]
    da, db = a.nz[cut], b.nz[cut]
    za, zb = (.08 / np.maximum(d, 1.e-9) for d in (da, db))
    stable = ((abs(za-zb) < .0001) & (za > near) & (za < far) &
              (delta(a.eye[cut], b.eye[cut]) <= 1))
    if not stable.any():
        raise ValueError("No matching eye depths and materials in crop")
    runs = {}
    for tag in a.runs:
        ca, ra = a.runs[tag]
        cb, rb = b.runs[tag]
        for r, d in ((ra, a.nz), (rb, b.nz)):
            if not np.isfinite(r).all() or np.any(r < 0) or np.any(r+1.e-7 < d):
                raise ValueError(f"Missing or invalid eye depth in {tag}")
        # A new nearer surface is the only legal depth replacement.
        ra, rb = ra[cut], rb[cut]
        repaired = (ra > da+1.e-7) != (rb > db+1.e-7)
        change = delta(ca[cut], cb[cut])
        def counts(mask):
            return dict(large=int((mask & (change > 30)).sum()),
                        severe=int((mask & (change > 50)).sum()),
                        large_with_one_repair=int((mask & repaired & (change > 30)).sum()),
                        mean_max_channel=float(change[mask].mean()))
        runs[tag] = dict(stable=counts(stable), total=counts(np.ones_like(stable)),
                         gaps_filled=int(((da == 0) & (ra > 0)).sum() +
                                         ((db == 0) & (rb > 0)).sum()))
    return dict(samples=int(stable.size), stable=int(stable.sum()),
                elapsed_ms=int(b.time-a.time), candidates=runs)


def filter_eye(frame, root, exe, guide):
    """Run the production filter on the recorded incident pass in isolation."""
    pose = frame.r['pose']
    with tempfile.TemporaryDirectory(prefix='gw2vr-contours-',dir=root) as scratch:
        for name, (pixels, depth) in frame.runs.items():
            src = root/frame.r['id']/f'{pose:02}-0-recheck-{name}.ppm'
            out = Path(scratch)/src.name
            args = [exe, '--file', src, out]
            if name in guide:
                args.append(src.with_suffix('.f32'))
            subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
            # image() is file-backed. Release the temporary mapping before
            # the directory closes, including on Windows.
            filtered = np.array(image(out), copy=True)
            if filtered.shape != pixels.shape:
                raise ValueError("Filter changed eye size")
            frame.runs[name] = filtered, depth


def run(root, tag, take, poses, region, near, far, smooth=None, guide=()):
    if not set(guide).issubset(tag) or (guide and not smooth):
        raise ValueError("Specify --smooth and a replay tag for each guided variant")
    rows, lighting = common_cases(root, tag)
    if not lighting:
        raise ValueError("Use an incident study")
    def frame(n):
        matches = [r for r in rows if Path(r['input']).resolve() == take.resolve() and r['pose'] == n]
        if len(matches) != 1:
            raise ValueError(f"Missing or ambiguous pose {n}")
        return Frame(matches[0], root, tag, lighting=True)
    a, b = map(frame, poses)
    result = compare(a, b, region, near, far)
    if smooth:
        root=data_folder(root)
        for view in a, b:
            filter_eye(view, root, smooth.resolve(strict=True), guide)
        result['guided'] = sorted(set(guide))
        result['smoothed'] = compare(a, b, region, near, far)['candidates']
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('root', type=Path)
    p.add_argument('take', type=Path)
    p.add_argument('--tag', action='append', required=True)
    p.add_argument('--poses', nargs=2, type=int, required=True)
    p.add_argument('--region', nargs=4, type=int, required=True)
    p.add_argument('--near', type=float, default=.08)
    p.add_argument('--far', type=float, default=1000)
    p.add_argument('--smooth', type=Path, metavar='EDGE_SMOOTH_TESTS')
    p.add_argument('--guide', action='append', default=[], metavar='TAG')
    print(json.dumps(run(**vars(p.parse_args())), indent=2))
