"""Check head turns, camera registration and stereo cadence in a simulator take.

Use on a level desk run with head rotation only, no lean, roll or zoom.
Run e.g. python MeasureStability.py path/to/eyes/series/01 --hz 80.

The simulator timeline is game capture time, not a headset compositor trace.
Do not interpret these counters as dropped frames. The GPU timer is sampled.
"""
from pathlib import Path
import argparse
import math
import numpy as np


def observe(pairs, frusta, hz=80):
    pairs = np.atleast_1d(pairs)
    frusta = np.atleast_1d(frusta)
    if (len(pairs) != len(frusta) or len(pairs) < 2 or
        not np.array_equal(pairs['seq'], frusta['seq']) or
        not np.array_equal(pairs['tick'], frusta['tick'])):
        raise ValueError("Need matching stereo pairs and frusta in recording order")
    if not math.isfinite(hz) or not 1 <= hz <= 1000:
        raise ValueError("Invalid refresh rate")
    interval = np.diff(pairs['ms'])
    avatar = np.column_stack([frusta['avatar' + k] for k in 'XYZ'])
    head = np.column_stack([pairs[k] for k in 'xyz'])
    angle = pairs['desk']
    if not (np.all(interval > 0) and np.all(np.isfinite(interval)) and
            np.all(np.isfinite(avatar)) and np.all(np.isfinite(head)) and
            np.all(np.isfinite(angle))):
        raise ValueError("Invalid clock or missing avatar and desk coordinates")
    # The position in pairs is the neutral observer before XR lean or IPD.
    # Remove the intended movement and mouse yaw before measuring a step.
    offset = head - avatar
    c, s = np.cos(angle), np.sin(angle)
    seat = np.column_stack((c*offset[:, 0] + s*offset[:, 2], offset[:, 1],
                            s*offset[:, 0] - c*offset[:, 2]))
    step = np.linalg.norm(np.diff(seat, axis=0), axis=1)*1000
    changed = np.diff(pairs['seq']) != 0
    budget = 1000 / hz
    return dict(pairs=len(pairs), scenes=int(np.count_nonzero(changed) + 1),
                interval_ms=np.percentile(interval, [50, 95, 99]).tolist(),
                over_twice=int(np.count_nonzero(interval > 2 * budget)),
                change_over_twice=int(np.count_nonzero(changed & (interval > 2 * budget))),
                seat_peak_mm=float(step.max()), seat_p95_mm=float(np.percentile(step, 95)),
                peak_at_pair=int(np.argmax(step) + 1),
                **registration(pairs, frusta, head))


def basis(yaw, pitch):
    """Rows convert a right-handed eye vector to the game's world axes."""
    x, z = np.sin(yaw), np.cos(yaw)
    forward = np.column_stack((-x*np.cos(pitch), np.sin(pitch), z*np.cos(pitch)))
    right = np.column_stack((z, np.zeros_like(yaw), x))
    return np.stack((right, np.cross(forward, right), -forward), axis=1)


def registration(pairs, frusta, origin):
    """Reconstruct both eyes independently of the game's changing camera.

    Compare against the simulator input. Head rotation with no lean leaves
    the centre fixed. A game-camera angle includes steering lag and can
    differ substantially from the requested orientation.
    """
    captured = basis(pairs['cy'], pairs['cp'])
    expected = -basis(pairs['yaw'] + pairs['desk'], pairs['pitch'])[:, 2]
    camera = np.column_stack([frusta['cam' + k] for k in 'XYZ'])
    if not np.all(np.isfinite([captured[:, 0], expected, camera])):
        raise ValueError("Invalid camera data")
    centers, errors = [], []
    for side in 'lr':
        q = np.column_stack([frusta[side + k] for k in 'XYZW'])
        v = np.column_stack([frusta[side + k] for k in 'xyz'])
        mag = np.linalg.norm(q, axis=1)
        if not np.all(np.abs(mag - 1) < .01) or not np.all(np.isfinite(v)):
            raise ValueError("Invalid eye pose")
        q /= mag[:, None]
        xyz = q[:, :3]
        axis = np.broadcast_to((0., 0., -1.), xyz.shape)
        look = axis + 2*np.cross(xyz, np.cross(xyz, axis) + q[:, 3:]*axis)
        gaze = np.einsum('ijk,ij->ik', captured, look)
        sine = np.linalg.norm(np.cross(gaze, expected), axis=1)
        cosine = np.sum(gaze * expected, axis=1)
        errors.append(np.degrees(np.arctan2(sine, cosine)))
        centers.append(camera + np.einsum('ijk,ij->ik', captured, v))
    midpoint = (centers[0] + centers[1]) * .5
    separation = np.linalg.norm(centers[1] - centers[0], axis=1)
    return dict(eye_center_peak_mm=float(np.max(np.linalg.norm(midpoint - origin, axis=1))*1000),
                gaze_peak_degrees=float(np.max(errors)), separation_span_mm=float(np.ptp(separation)*1000))


def stages(rows):
    """Timed sections of the XR worker, allowing absent optional stages."""
    rows = np.atleast_2d(rows)
    if rows.shape[1] != 20:
        raise ValueError("Expected worker.tsv with a clock, frame and 18 stamps")
    out = {}
    for name, a, b in [('acquire_resources', 10, 11), ('match_surfaces', 11, 12),
                       ('prepare_previous', 2, 9), ('finish_pair', 15, 16)]:
        start, end = rows[:, a + 2], rows[:, b + 2]
        values = (end - start)[(start >= 0) & (end >= start) & np.isfinite(end)]
        if len(values):
            out[name] = dict(samples=len(values), ms=np.percentile(values, [50, 95, 99]).tolist(),
                             peak_ms=float(values.max()))
    return out


def report(folder, hz):
    def read(name):
        return np.atleast_1d(np.genfromtxt(folder / (name + '.tsv'), names=True))

    pairs = read('pairs')
    result = observe(pairs, read('frusta'), hz)
    # Use only the clocks inside this take. A directory can span several
    # calibration sessions, or switch to diagnostic readbacks after a turn.
    for filename in ('worker', 'timing'):
        path = folder.parent.parent / (filename + '.tsv')
        if not path.is_file():
            continue
        rows = np.loadtxt(path, ndmin=2)
        rows = rows[(rows[:, 0] >= pairs['tick'][0]) & (rows[:, 0] <= pairs['tick'][-1])]
        if len(rows) and filename == 'worker':
            result['worker'] = stages(rows)
        elif len(rows) and rows.shape[1] == 39:
            gpu = rows[:, -1]
            gpu = gpu[np.isfinite(gpu) & (gpu > 0)]
            if len(gpu):
                result['gpu'] = dict(samples=len(gpu), ms=np.percentile(gpu, [50, 95, 99]).tolist(),
                                     over_budget=int(np.count_nonzero(gpu > 1000 / hz)))
    return result


if __name__ == '__main__':
    import json
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('take', type=Path, help='One series/01 directory')
    parser.add_argument('--hz', type=float, default=80)
    options = parser.parse_args()
    print(json.dumps(report(options.take, options.hz), indent=2, allow_nan=False))
