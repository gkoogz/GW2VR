"""Compare the ground near a transparent effect with independent controls.

Use paired LitStereoTests --gpu-study-response outputs from the same capture.
Choose the test population using recorded inputs alone. A control starts at
the exact same RGB elsewhere in the scene, well outside the light source.
The game supplies the final colour of that control. No shader from either
candidate supplies the expected answer. Each variant is also checked for
regressions against the first on the same pixels, and for any change to
the receiver behind a measured foreground effect anywhere in the image.
This measures the receiver before eye projection, so it cannot verify
placement of the moved light in stereo.
"""
import argparse
import json
from pathlib import Path
import re

import numpy as np

from CompareWorld import flat, image, row, surface_projection
from MeasureDisplay import display
from StudyExposure import matching_colours


def expand(mask, radius):
    """Square support clipped at the edges, without wrapping to the other side."""
    if radius < 0 or mask.ndim != 2:
        raise ValueError('Invalid footprint')
    h, w = mask.shape
    data = np.zeros((h+1, w+1), dtype=np.int32)
    data[1:, 1:] = mask
    data.cumsum(axis=0, out=data)
    data.cumsum(axis=1, out=data)
    x = np.arange(w)
    y = np.arange(h)[:, None]
    x0, x1 = np.maximum(0, x-radius), np.minimum(w, x+radius+1)
    y0, y1 = np.maximum(0, y-radius), np.minimum(h, y+radius+1)
    return data[y1, x1]-data[y1, x0] > data[y0, x1]-data[y0, x0]


def choose(pre, post, world, depth, far, coverage, accepted, meta, region=None):
    if (pre.shape != post.shape or pre.shape != world.shape or
            pre.shape != (*depth.shape, 3) or depth.shape != coverage.shape or
            depth.shape != accepted.shape or not np.isfinite(far) or far <= .08):
        raise ValueError('Mismatched inputs')
    raw, native, slope, offset = surface_projection(coverage, accepted, meta)
    clear = np.all(pre == post, axis=2)
    valid = (depth > 0) & (depth < .998)
    distance = offset / np.minimum(raw-slope, -1.e-8)
    front = native & (distance > .08) & (distance < .96*depth*far)
    lit = front & ((post.astype(np.int16)-pre.astype(np.int16)).max(axis=2) > 4)
    scale = depth.shape[0]/1440
    targets = front & valid & clear & expand(lit, max(1, round(14*scale)))
    controls = valid & clear & ~native & ~expand(~clear, max(2, round(24*scale)))
    if region is not None:
        x, y, right, bottom = region
        if not (0 <= x < right <= depth.shape[1] and 0 <= y < bottom <= depth.shape[0]):
            raise ValueError('Region outside the source image')
        targets[:y] = targets[bottom:] = False
        targets[:, :x] = targets[:, right:] = False
    return matching_colours(pre, world, targets, controls)


def errors(clean, curve, ids, reference):
    return display(clean.reshape(-1, 3)[ids], curve)-reference


def score(clean, curve, ids, reference):
    if not len(ids):
        return {}
    err = errors(clean, curve, ids, reference)
    largest = np.abs(err).max(axis=1)
    return dict(mean_abs_max=float(largest.mean()),
                above8=int((largest > 8).sum()), above16=int((largest > 16).sum()),
                brighter8=int((err.max(1) > 8).sum()), darker8=int((err.min(1) < -8).sum()))


def change(base, candidate, cores, ids, reference):
    """Count losses even if a larger improvement elsewhere hides them."""
    old, old_curve = base
    new, new_curve = candidate
    if new.shape != old.shape or cores.shape != old.shape[:2] or cores.dtype != bool:
        raise ValueError('Invalid comparison masks')
    moved = np.any(old != new, axis=2)
    result = dict(same_curve=bool(np.array_equal(old_curve, new_curve)),
                  changed=int(moved.sum()), brighter=int(np.any(new > old, axis=2).sum()),
                  changed_at_core=int((moved & cores).sum()))
    if len(ids):
        before = np.abs(errors(*base, ids, reference)).max(axis=1)
        after = np.abs(errors(*candidate, ids, reference)).max(axis=1)
        gap = after-before
        result.update(worse=int((gap > 0).sum()), worse4=int((gap > 4).sum()),
                      better8=int((gap < -8).sum()))
    return result


def compare(take, pose, variants, region=None):
    prefix = f'{pose:02}-0-'
    eye = row(take/'eyes.tsv', pose, 0)
    meta = row(take/'coverage.tsv', pose)
    shape = tuple(eye[[4, 3]].astype(int))
    pre, post, world = [image(take/(prefix+t+'.ppm')) for t in ('before', 'after', 'world')]
    depth, coverage, accepted = [flat(take/(prefix+t+'.f32'), shape)
                                 for t in ('depth', 'coverage', 'accepted')]
    count, ids, expected = choose(pre, post, world, depth, eye[5], coverage, accepted, meta, region)
    cores = np.any(post != pre, axis=2)
    record = dict(pose=pose, tested=count, matched=len(ids), cores=int(cores.sum()),
                  scores={}, changes={})
    base = None
    for root, tag in variants:
        if not re.fullmatch(r'[A-Za-z0-9_]+', tag) or tag in record['scores']:
            raise ValueError('Invalid or duplicate replay tag')
        name = prefix+'recheck-'+tag
        clean = image(Path(root)/(name+'-clean.ppm'))
        curve = np.fromfile(Path(root)/(name+'-display.f32'), '<f4').reshape(7, 4)[:, :3]
        if clean.shape != pre.shape or not np.isfinite(curve).all():
            raise ValueError('Invalid replay')
        record['scores'][tag] = score(clean, curve, ids, expected)
        if base is None:
            base = clean, curve
            record['baseline'] = tag
        else:
            record['changes'][tag] = change(base, (clean, curve), cores, ids, expected)
    return record


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('take', type=Path)
    p.add_argument('--pose', type=int, action='append', required=True)
    p.add_argument('--variant', action='append', nargs=2, metavar=('OUTPUT', 'TAG'), required=True)
    p.add_argument('--region', nargs=4, type=int, metavar=('X', 'Y', 'RIGHT', 'BOTTOM'))
    a = p.parse_args()
    for n in a.pose:
        print(json.dumps(compare(a.take, n, a.variant, a.region)))
