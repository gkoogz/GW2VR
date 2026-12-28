"""Check rapid changes in a stationary simulator take.

Pass-trace averages sixteen pixels in each cell. Current recordings also
carry one native green sample. The two measurements distinguish texture
sparkle from changes across larger patches. Camera and eye grids have
different projections. Supply their regions independently. Only the left
eye has intermediate stages. The steady-image stream covers both eyes.

Changes include wind, animation, light and legitimate visibility changes.
A still head is necessary here. Use AttributeChanges for moving views.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from AttributeChanges import load_passes
from MeasureJitter import frustum, load_trace


def rectangle(values, limit=192):
    x, y, right, bottom = values
    if not (0 <= x < right <= limit and 0 <= y < bottom <= limit):
        raise ValueError(f"Region must be inside the {limit} by {limit} grid")
    return np.s_[y:bottom, x:right]


def same_view(pairs, lens, indexes):
    if not len(indexes):
        raise ValueError("Missing views in the requested interval")
    # Verify stored transforms, including the actual independently offset
    # eyes. The simulator request alone cannot rule out a camera handoff.
    # Positions are in metres. A camera-relative eye translation picks up
    # roughly 30-60 micrometres of quantisation near this map's boundary.
    # Use one 0.1 mm limit for both origins. Keep rotations and lens slopes
    # on a distinct, tighter limit.
    for table, fields, tolerance in (
            (pairs, ('yaw', 'pitch', 'desk', 'cy', 'cp'), 2.e-5),
            (lens, ('camX', 'camY', 'camZ') + tuple(i+j for i in 'lr' for j in 'xyz'), .0001),
            (lens, ('h', 'v') + tuple(i+j for i in 'lr' for j in 'XYZWlrdu'), 2.e-5)):
        for name in fields:
            data = table[name][indexes]
            if not np.isfinite(data).all() or np.ptp(data) > tolerance:
                raise ValueError(f"View changed ({name}). Use a stationary take.")


def stats(samples, valid, threshold, material=None):
    """Count a reversal only if both changes exceed the threshold."""
    gap = np.diff(samples.astype(np.int16), axis=0)
    delta = np.abs(gap)
    two = valid[1:] & valid[:-1]
    if not two.any():
        raise ValueError("No uninterrupted sequence of three views")
    jumps = delta > threshold
    reversal = ((gap[1:] < 0) != (gap[:-1] < 0)) & jumps[1:] & jumps[:-1]
    changes = delta[valid].ravel()
    triples = reversal[two]
    result = dict(comparisons=int(changes.size), mean_abs=float(changes.mean()),
                  p995=float(np.percentile(changes, 99.5)),
                  jumps=int(np.count_nonzero(changes > threshold)),
                  jump_percent=100*float((changes > threshold).mean()),
                  triples=int(triples.size), reversals=int(triples.sum()),
                  reversal_percent=100*float(triples.mean()))
    if material is not None:
        # A steady sample is evidence, not identification of a surface.
        # Two different objects can have equal green values.
        stable = np.diff(material.astype(np.int16), axis=0)[valid] == 0
        result.update(steady_green=int(stable.sum()),
                      jumps_with_steady_green=int((stable & jumps[valid]).sum()))
    return result


def measure(directory, region, desktop=None, start=3500, end=21200, min_ms=25,
            max_ms=90, threshold=28):
    if not (0 <= start < end and 0 <= min_ms < max_ms and 0 < threshold < 255):
        raise ValueError("Check the times and threshold")
    eye_crop = rectangle(region)
    if desktop is not None:
        camera_crop = rectangle(desktop)
    pairs, lens, images, lost = load_trace(directory)
    by_pair, dropped = load_passes(directory, pairs, detail=True)
    required = {'opaque', 'lit', 'graded'}
    if desktop is not None:
        required.update(('desktop', 'separated'))
    ids = np.array([i for i, row in by_pair.items()
                    if start < pairs['ms'][i] < end and required.issubset(row)], dtype=int)
    if len(ids) < 3:
        raise ValueError("Too few complete scenes")
    same_view(pairs, lens, ids)
    for eye in (0, 1):
        frustum(lens[ids[0]], eye, 1, 1)
    dt = np.diff(pairs['ms'][ids])
    valid = (dt > min_ms) & (dt < max_ms) & (np.diff(pairs['seq'][ids]) == 1)
    if not valid.any():
        raise ValueError("No adjacent updates within the requested cadence")
    report = dict(updates=len(ids), adjacent=int(valid.sum()), threshold=threshold,
                  median_ms=float(np.median(dt[valid])), lost_passes=int(dropped),
                  lost_images=int(lost), eye_region=region, camera_region=desktop)
    for stage in sorted(required):
        camera = stage in ('desktop', 'separated')
        crop = camera_crop if camera else eye_crop
        def values(name, channel):
            return np.stack([by_pair[i][name][crop][:, :, channel] for i in ids])
        data = {}
        for channel, label in ((3, 'single'), (1, 'area')):
            raw = None if camera or stage == 'opaque' else values('opaque', channel)
            data[label] = stats(values(stage, channel), valid, threshold, raw)
        report[stage] = data

    # A repeat of the same capture is useful as a negative control.
    # Compare the finished images at the same normalised location. Offset
    # the right eye by the change of optical centre, not half a screen.
    for eye, side in enumerate('lr'):
        group = images[(images['eye'] == eye) & (images['pair'] >= ids[0]) &
                       (images['pair'] <= ids[-1])]
        if len(group) < 2:
            raise ValueError(f"Missing finished images for eye {side}")
        idx = group['pair'].astype(int)
        same_view(pairs, lens, idx)
        sz = np.array(group['image'].shape[1:][::-1])
        r = lens[ids[0]]
        def centre(s):
            return np.array([-r[s+'l']/(r[s+'r']-r[s+'l']), r[s+'u']/(r[s+'u']-r[s+'d'])])
        bounds = np.rint((np.reshape(region, (2, 2))/192 + centre(side)-centre('l'))*sz)
        (x, y), (right, bottom) = np.clip(bounds, 0, sz).astype(int)
        if right <= x or bottom <= y:
            raise ValueError("Region outside other eye")
        keep = np.diff(idx) == 1
        same = keep & (np.diff(pairs['seq'][idx]) == 0)
        signal = group['image'][:, y:bottom, x:right]
        repeated = np.abs(np.diff(signal.astype(np.int16), axis=0)[same])
        report[side+'_repeat'] = dict(pairs=int(same.sum()),
                                       changed=int(np.count_nonzero(repeated)),
                                       jumps=int(np.count_nonzero(repeated > threshold)),
                                       samples=int(repeated.size))
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--region', required=True, nargs=4, type=int, metavar=('X', 'Y', 'RIGHT', 'BOTTOM'))
    parser.add_argument('--desktop', nargs=4, type=int)
    for name, default in (('start', 3500), ('end', 21200), ('min-ms', 25), ('max-ms', 90), ('threshold', 28)):
        parser.add_argument('--'+name, type=int, default=default)
    print(json.dumps(measure(**vars(parser.parse_args())), indent=2))
