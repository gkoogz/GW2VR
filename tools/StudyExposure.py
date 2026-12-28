"""Find duplicate silhouettes hidden by correct geometry or depth.

For each changed sky pixel, use other clear rays with the exact same
pre-effect RGB in the same frame as controls. Their median observed colour
is a counterfactual for the sky behind the foreground. Reject ambiguous
controls and report sampling coverage. No scene IDs, horizons or RGB masks.
"""
import argparse
from pathlib import Path
import json

import numpy as np

from MeasureRender import rgb


def matching_controls(pre, post, depth, world, sky=True, *, probes=None,
                      minimum=4, spread=3):
    if not (pre.shape == post.shape == world.shape == (*depth.shape, 3)):
        raise ValueError('Mismatched source dimensions')
    use = (depth >= .998) & (depth <= 1.01) if sky else (depth > 0) & (depth < .998)
    clear = np.all(pre == post, axis=2)
    hidden = use & ~clear
    if probes is not None:
        hidden &= probes
    return matching_colours(pre, world, hidden, use & clear, minimum, spread)


def matching_colours(pre, world, targets, controls, minimum=4, spread=3):
    """Use disjoint targets and controls chosen before inspecting any replay."""
    if (pre.shape != world.shape or pre.shape != (*targets.shape, 3) or
            targets.shape != controls.shape or minimum < 1 or spread < 0 or
            np.any(targets & controls)):
        raise ValueError('Invalid sample groups')
    query = np.flatnonzero(targets)
    samples = np.flatnonzero(controls)
    keys = pre.reshape(-1, 3).astype(np.int32) @ np.array([65536, 256, 1], np.int32)
    # Only aggregate colours actually needed for the tested pixels.
    palette, inverse = np.unique(keys[query], return_inverse=True)
    inverse = inverse.reshape(-1)
    if not len(query) or not len(samples):
        return len(query), np.empty(0, np.int64), np.empty((0, 3), np.float32)
    index = np.searchsorted(palette, keys[samples])
    match = (index < len(palette)) & (palette[index.clip(max=len(palette)-1)] == keys[samples])
    index = index[match]
    values = world.reshape(-1, 3)[samples[match]]
    count = np.bincount(index, minlength=len(palette))
    reliable = count >= minimum
    target = np.zeros((len(palette), 3), np.float32)
    ends = np.cumsum(count)
    for channel in range(3):
        # Per-colour quantiles, without a loop over unique colours.
        if not len(values):
            reliable[:] = False
            break
        v = values[:, channel]
        sorted_v = v[np.lexsort((v, index))]
        lo, middle, hi = [sorted_v[(ends-count + (count-1)*q//4).clip(0, len(v)-1)]
                          for q in (1, 2, 3)]
        reliable &= (hi.astype(int) - lo <= spread)
        target[:, channel] = middle
    eligible = reliable[inverse]
    return len(query), query[eligible], target[inverse[eligible]]


def report(clean, curve, query, expected):
    from MeasureDisplay import display
    if not len(query):
        return {}
    result = display(clean.reshape(-1, 3)[query], curve)
    err = result - expected
    sizes = abs(err).max(1)
    return dict(matched=len(query), p50=float(np.median(sizes)),
                p95=float(np.percentile(sizes, 95)), mean=round(float(sizes.mean()), 3),
                above8=int(np.count_nonzero(sizes > 8)),
                bias=np.round(err.mean(0, dtype=np.float64), 2).tolist())


def compare(folder, pose, alternatives=()):
    prefix = f'{pose:02}-0-'
    def load(name):
        return rgb(folder / (prefix + name + '.ppm'))
    pre, post, world, old = map(load, ('before', 'after', 'world', 'clean'))
    depth = np.fromfile(folder / (prefix + 'depth.f32'), '<f4').reshape(pre.shape[:2])
    saved = folder / (prefix + 'display.f32')
    curve_files = [root / (prefix + 'recheck-' + root.name + '-display.f32') for root in alternatives]
    source = saved if saved.exists() else next((file for file in curve_files if file.exists()), None)
    if source is None:
        raise ValueError('Missing curve. Re-run LitStereoTests --study-response on the recorded buffers.')
    coeff = np.fromfile(source, '<f4').reshape(7, 4)[:, :3]
    if not np.all(np.isfinite(coeff)):
        raise ValueError('Invalid recorded display transform')
    total, query, expected = matching_controls(pre, post, depth, world)
    record = dict(pose=pose, changed_sky=total, matched=len(query),
                  curve='saved' if source == saved else 'refit',
                  captured=report(old, coeff, query, expected))
    for source, path in zip(alternatives, curve_files):
        if path.is_file():
            model = np.fromfile(path, '<f4').reshape(7, 4)[:, :3]
            if not np.allclose(coeff, model, rtol=0., atol=1e-3):
                raise ValueError('Display response differs across replays')
        # Applicable only to replays that leave the final display curve unchanged.
        name = prefix + 'recheck-' + source.name + '-clean.ppm'
        proposed = rgb(source / name)
        if proposed.shape != old.shape:
            raise ValueError('Mismatched replay')
        record[source.name] = report(proposed, coeff, query, expected)
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--poses', type=int, nargs='+')
    args = parser.parse_args()
    poses = args.poses or sorted(int(path.name.split('-')[0])
                               for path in args.folder.glob('*-0-before.ppm'))
    if not poses:
        parser.error('No matched display data')
    for pose in poses:
        print(json.dumps(compare(args.folder, pose, args.replay)))


if __name__ == '__main__':
    main()
