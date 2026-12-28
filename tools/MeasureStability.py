"""Check head turns, camera registration and stereo cadence in a simulator take.

Use on a level desk run with head rotation only, no lean, roll or zoom.
For the simulator's observer-only pan with side-to-side lean add --pan.
This reports eye travel relative to the seat, which includes intentional lean.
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


def capture_basis(pairs, frusta):
    """Rebuild the recorded camera including roll. Old traces assumed level."""
    level = basis(pairs['cy'], pairs['cp'])
    fields = tuple('cUp' + c for c in 'XYZ')
    names = frusta if isinstance(frusta, dict) else frusta.dtype.names
    if not any(k in names for k in fields):
        return level
    up = np.column_stack([frusta[k] for k in fields])
    forward = -level[:, 2]
    right = np.cross(up, forward)
    length = np.linalg.norm(right, axis=1)
    if not (np.all(np.abs(length - 1) < .002) and
            np.all(np.abs(np.sum(up*forward, axis=1)) < .002)):
        raise ValueError('Invalid camera up vector')
    right /= length[:, None]
    return np.stack((right, np.cross(forward, right), -forward), axis=1)


def registration(pairs, frusta, origin):
    """Reconstruct both eyes independently of the game's changing camera.

    Compare against the simulator input. Head rotation with no lean leaves
    the centre fixed. A game-camera angle includes steering lag and can
    differ substantially from the requested orientation.
    """
    captured = capture_basis(pairs, frusta)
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


def pan_target(t):
    """Animated desk input of MotionCheck.Pan, relative to take start."""
    a = np.clip((t-1.3)*1.25, 0, 1)*np.clip((12.-t)*1.25, 0, 1)
    travel = a*(76*np.sin(4.1*t)+15*np.sin(7.6*t))
    return -.22*np.copysign(np.floor(np.abs(travel)+.5), travel)


def pan_motion(pairs):
    """Compare the requested turn with the heading latched for the stereo pair.

    Use the observer-only pan. A head-only recording has no mouse stimulus.
    Measure horizontal desk rotation independently of the simulated head.
    Count each pair once even when it reuses an earlier scene.
    """
    sec = pairs['ms']*.001
    desk = np.degrees(np.unwrap(pairs['desk']))
    dt = np.diff(sec)
    if (len(dt) < 3 or sec[0] > .1 or sec[-1] < 12.5 or not np.all(dt > 0)
            or not np.all(np.isfinite([sec, desk]))):
        raise ValueError('Need one complete pan and a monotonic clock')
    pan = desk-desk[0]
    # Ignore the quiet start and release when counting motionless intervals.
    moving = (sec > 1.6) & (sec < 11.9)
    intervals = moving[1:]
    adjacent = intervals[1:] & intervals[:-1]
    if np.count_nonzero(adjacent) < 100 or np.ptp(pan[moving]) < 10:
        raise ValueError('Insufficient moving pairs for the observer pan')
    speed = np.diff(desk)/dt
    delta = np.diff(speed)[adjacent]
    gap = (pan-pan_target(sec))[moving]

    def miss(source):
        compare = basis(pairs[source+'y'], pairs[source+'p'])[:, 2]
        wanted = basis(pairs['desk']+pairs['yaw'], pairs['pitch'])[:, 2]
        cosine = np.sum(compare*wanted, axis=1)
        return np.degrees(np.arccos(np.clip(cosine[moving], -1, 1)))

    def p95(values):
        if not np.all(np.isfinite(values)):
            raise ValueError('Invalid pan or viewing angles')
        return float(np.percentile(np.abs(values), 95))

    return dict(moving_pairs=int(np.count_nonzero(moving)),
                sweep_deg=float(np.ptp(pan)), final_deg=float(pan[-1]),
                still_percent=float(100*np.mean(np.abs(np.diff(desk)[intervals]) < .01)),
                speed_p95_dps=p95(speed[intervals]), speed_change_p95_dps=p95(delta),
                target_p95_deg=p95(gap), target_rms_deg=float(np.sqrt(np.mean(gap**2))),
                peak_interval_ms=float(1000*dt[intervals].max()),
                scene_age_p95_ms=p95(pairs['sceneAge'][moving]),
                scene_axis_p95_deg=p95(miss('c')), source_axis_p95_deg=p95(miss('s')))


def report(folder, hz, pan=False):
    def read(name):
        return np.atleast_1d(np.genfromtxt(folder / (name + '.tsv'), names=True))

    pairs = read('pairs')
    result = observe(pairs, read('frusta'), hz)
    if pan:
        if (folder / 'physical').exists():
            raise ValueError('Use the observer-only pan without the physical flag')
        result['pan'] = pan_motion(pairs)
        result['eye_travel_peak_mm'] = result.pop('eye_center_peak_mm')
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
    parser.add_argument('--pan', action='store_true', help='Score the MotionCheck observer pan')
    options = parser.parse_args()
    print(json.dumps(report(options.take, options.hz, options.pan), indent=2, allow_nan=False))
