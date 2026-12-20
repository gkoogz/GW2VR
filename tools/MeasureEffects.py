"""Compare a single postprocess control with its two live all-off neighbours.

Measure common static surfaces, not full-frame pixel differences. The camera
orbits a little differently on every sweep. Use game camera extrinsics,
desktop Z and both actual view transforms to track world points.
"""
import argparse
import csv
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter
from MeasureDisplay import display
from MeasureSeries import summarize

# Omit the coincident diagnostic pair and in-motion sweep from photometry.
# MeasureSeries still verifies all 12 pairs and measures camera rotation.
POSES = (1, 2, 8, 10, 12)
WEIGHTS = np.array([.2126, .7152, .0722], dtype=np.float32)


def axes(cam):
    up, f = cam[5:8], cam[2:5]
    return np.stack([np.cross(up, f), up, -f]), cam[[8, 1, 9]]


def positions(pixels, z, size, tangents):
    xy = ((pixels + .5) / size - .5) * [2., -2.] * tangents
    return np.column_stack((xy, -np.ones(len(z)))) * z[:, None]


def project(p, row, size):
    """Desktop coordinates to eye pixel centres. No rounding until sampling."""
    p = p - row[14:17]
    q = -row[10:13]
    p = p + 2 * np.cross(q, np.cross(q, p) + row[13] * p)
    z = -p[:, 2]
    lo = row[[17, 20]]
    hi = row[[18, 19]]
    uv = (p[:, :2] / np.maximum(z[:, None], .001) - lo) / (hi - lo)
    return uv * size - .5, z


def safe_pixels(xy, size, margin):
    inside = ((xy >= margin) & (xy < size - margin)).all(axis=1)
    return inside, np.rint(xy.clip(margin, size - margin - 1)).astype(int).T


def graded(im, curve):
    if curve is None or not curve.is_file():
        return im
    # Compare like colours after the shared display function. The two
    # intermediate images are stored before this function.
    coeff = np.fromfile(curve, '<f4').reshape(7, 4)[:, :3]
    return Image.fromarray(display(np.asarray(im), coeff).astype(np.uint8))


def sample_color(path, ij, radius, curve=None):
    with Image.open(path) as im:
        data = np.asarray(graded(im, curve).filter(ImageFilter.BoxBlur(radius)))
        x, y = ij
        return data[y, x].astype(np.float32)


def sample_detail(path, ij, step, curve=None):
    """Magnitude of a local residual after matching pixel footprints."""
    x, y = ij
    with Image.open(path) as im:
        data = np.asarray(graded(im, curve))

    def patch(dx, dy):
        return sum(data[y + dy + v, x + dx + u].astype(np.float32)
                   for u in range(step) for v in range(step)) / (step * step)

    neighbours = patch(step, 0) + patch(-step, 0) + patch(0, step) + patch(0, -step)
    return np.abs(patch(0, 0) - neighbours * .25)


class Capture:
    def __init__(self, folder):
        self.folder = folder
        self.rows = np.loadtxt(folder / "eyes.tsv")
        self.cameras = {int(c[0]): axes(c) for c in np.loadtxt(folder / 'camera.tsv')}

    def samples(self, pose, world=None, detail=False):
        a, b = self.rows[self.rows[:, 0] == pose]
        size = a[3:5].astype(int)
        basis, origin = self.cameras[pose]
        d = self.folder
        base = f"{pose:02}-0-"
        depth = np.fromfile(d / (base+'depth.f32'), '<f4').reshape(*size[::-1]) * a[5]
        if world is None:
            y, x = np.mgrid[8:size[1]-8:7, 8:size[0]-8:7].reshape(2, -1)
            p = positions(np.c_[x, y], depth[y, x], size, a[6:8])
            world = p @ basis + origin
        else:
            p = (world - origin) @ basis.T
        uv = (.5 + [.5, -.5] * p[:, :2] / np.maximum(-p[:, 2:], .001) / a[6:8]) * size - .5
        valid, (x, y) = safe_pixels(uv, size, 6)
        z = -p[:, 2]
        valid &= (z > .08) & (z < .998 * a[5])
        for dx, dy in [(0, 0), (4, 0), (-4, 0), (0, 4), (0, -4)]:
            valid &= np.abs(depth[y+dy, x+dx] - z) < .015 * z
        with Image.open(d / (base+'final.ppm')) as image:
            view = np.array(image.size)
        if detail:
            # The two simulator lenses share the same angular resolution.
            # Approximate a single eye pixel at the desktop's higher density.
            eyes = np.stack((a, b))
            span = np.abs(eyes[:, [18, 19]] - eyes[:, [17, 20]])
            ratio = size * span / (2 * a[6:8] * view)
            step = int(np.rint(np.mean(ratio)))
            if not 1 <= step <= 3 or not np.allclose(ratio, step, rtol=.05):
                raise ValueError("No common pixel scale for these projections")
            sample, desktop_size, eye_size = sample_detail, step, 1
        else:
            sample, desktop_size, eye_size = sample_color, 4, 2
        out = [sample(d / (base+'world.ppm'), (x,y), desktop_size)]
        native = np.fromfile(d / (base+'native-depth.f32'), '<f4').reshape(*view[::-1])
        for eye, row in enumerate((a, b)):
            xy, ez = project(p, row, view)
            good, (u,v) = safe_pixels(xy, view, 3)
            valid &= good & (ez > .08)
            if eye == 0:
                valid &= np.abs(native[v, u] * ez - .08) < .0008
                # The simulator always archives the pre-late image on the left.
                # Track it separately without throwing out the actual final eyes.
                pre_late = sample(d / (base+'fx.ppm'), (u,v), eye_size, d / (base+'display.f32'))
            out.append(sample(d / f'{pose:02}-{eye}-final.ppm', (u,v), eye_size))
        out.append(pre_late)
        return world, valid, np.stack(out, axis=1)


def paired_samples(before, on, after, pose, detail=False, layers=False):
    world, ok, mid = on.samples(pose, detail=detail)
    _, first_ok, first = before.samples(pose, world, detail)
    _, last_ok, last = after.samples(pose, world, detail)
    keep = ok & first_ok & last_ok
    if keep.sum() < 1000:
        raise ValueError(f'{on.folder} pose {pose} insufficient overlap')
    matched = np.stack([first[keep], mid[keep], last[keep]], axis=1)
    if detail:
        basis, origin = on.cameras[pose]
        return -((world[keep] - origin) @ basis[2]), matched @ WEIGHTS
    if layers:
        # Group the samples only by the game's source buffers. Choosing
        # regions by eye error would bias the comparisons toward failures.
        width, height = on.rows[on.rows[:, 0] == pose][0, 3:5].astype(int)
        y, x = np.mgrid[8:height-8:7, 8:width-8:7].reshape(2, -1)[:, keep]

        def source(tag):
            return sample_color(on.folder / f'{pose:02}-0-{tag}.ppm', (x, y), 4)

        clean, pre, post = map(source, ('clean', 'before', 'after'))
        separated = ((np.abs(post-pre).max(1) >= 3) &
                     (np.abs(clean-pre).max(1) <= 1))
        base = f'{pose:02}-0-'
        graded = sample_color(on.folder / (base+'clean.ppm'), (x,y), 4, on.folder / (base+'display.f32'))
        finished = (np.abs(graded-mid[keep, 0]).max(1) <= 1) & ~separated
        low, high = first[keep], last[keep]
        change = (mid[keep] - (low + high) * .5) @ WEIGHTS
        drift = (high - low) @ WEIGHTS * .5
        return separated, finished, change, drift
    return matched


def calculate(data):
    # data has axes [sample, take, view, RGB]
    off1, on, off2 = data.transpose(1,0,2,3)
    off = (off1 + off2) * .5
    lum = on[:, :3] @ WEIGHTS
    # Pool the two baselines for tail statistics. Averaging the images first
    # would reduce their per-pixel variation compared to a single effect run.
    control = np.concatenate((off1, off2))[:, :3] @ WEIGHTS
    results = dict(positions=len(on))
    for i, name in enumerate(('desktop', 'left', 'right', 'before_late_left')):
        diff = on[:, i] - off[:, i]
        noise = (off2[:, i] - off1[:, i]) * .5
        results[name+'_change'] = (diff @ WEIGHTS).mean()
        results[name+'_off_drift'] = (noise @ WEIGHTS).mean()
        results[name+'_rgb_mae'] = np.abs(diff).mean()
        results[name+'_rgb_noise'] = np.abs(noise).mean()
        for channel, shift in zip('rgb', diff.mean(axis=0)):
            results[name+'_'+channel] = shift
    for name, take in zip(('off1', 'on', 'off2'), (off1, on, off2)):
        results[name+'_late_change_pct'] = 100 * (np.abs(take[:,1] - take[:,3]).max(1) >= 24).mean()
    for y, tag in [(lum, 'on'), (control, 'off')]:
        bias = y[:, 1:] - y[:, :1]
        results[tag+'_both_darker_pct'] = (bias.max(axis=1) < -24).mean() * 100
        results[tag+'_lr_p90'] = np.percentile(np.abs(y[:, 1] - y[:, 2]), 90)
        results[tag+'_eye_error_p90'] = np.percentile(np.abs(bias), 90)
    return {k:round(float(v),3) if k!='positions' else v for k,v in results.items()}


def detail_by_distance(takes):
    parts = [paired_samples(*takes, pose, detail=True) for pose in POSES]
    depth, residual = (np.concatenate(part) for part in zip(*parts))
    results = {}
    for name, mask in [('near', depth < 25), ('far', depth > 100)]:
        count = int(mask.sum())
        results[name+'_positions'] = count
        if count < 1000:
            raise ValueError(f'Insufficient {name} detail samples')
        before, on, after = residual[mask].mean(axis=0, dtype=np.float64)
        off = (before + after) * .5
        if np.any(off <= 0):
            raise ValueError(f'Flat {name} detail baseline')
        for j, view in enumerate(('desktop', 'left', 'right', 'before_late_left')):
            prefix = name + '_' + view
            results[prefix+'_change_pct'] = round(100 * (on[j] / off[j] - 1), 3)
            results[prefix+'_off_drift_pct'] = round(50 * (after[j] - before[j]) / off[j], 3)
    return results


def layer_rows(takes, i):
    """Compare regions matching pre-transparency or finished source color."""
    parts = []
    for pose in (*POSES, 'all'):
        if pose == 'all':
            split, full, diff, drift = map(np.concatenate, zip(*parts))
        else:
            parts.append(paired_samples(*takes, pose, layers=True))
            split, full, diff, drift = parts[-1]
        groups = [('separated', split), ('finished', full)]
        if pose == 'all':
            groups.append(('other', ~(split | full)))
        for name, mask in groups:
            if mask.sum() < 100:
                continue
            row = dict(take=i, pose=pose, source=name, positions=int(mask.sum()))
            for values, suffix in [(diff, 'change'), (drift, 'half_control_drift')]:
                for view, value in zip(('desktop', 'left', 'right', 'pre_late_left'),
                                       values[mask].mean(0).round(2)):
                    row[view + '_' + suffix] = value
            yield row


def checked_takes(series, i):
    paths = [series / f'{k:02}' for k in (i-1,i,i+1)]
    summaries = [summarize(d) for d in paths]
    if not all((d/'complete').is_file() and s['full_turn'] and s['pairs_with_fx']==12
               and not s['mismatched_late_pairs'] for d,s in zip(paths,summaries)):
        raise ValueError('Incomplete or unpaired sweep')
    if any(s['label'] != 'All off' for s in summaries[::2]) or summaries[1]['label']=='All off':
        raise ValueError('Expected off / effect / off')
    return summaries[1], [Capture(d) for d in paths]


def compare(series, i, detail=False):
    summary, takes = checked_takes(series, i)
    if detail:
        return {**summary, **detail_by_distance(takes)}
    slices = [paired_samples(*takes, pose) for pose in POSES]
    return {**summary, **calculate(np.concatenate(slices))}


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('series', type=Path)
    parser.add_argument('csv', type=Path)
    parser.add_argument('takes', type=int, nargs='+')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--detail', action='store_true',
                       help='compare changes in near and far detail at matched pixel scales')
    modes.add_argument('--layers', action='store_true',
                       help='group color changes by the source buffer retained by the renderer')
    args = parser.parse_args()
    if args.layers:
        results = [row for i in args.takes for row in layer_rows(checked_takes(args.series, i)[1], i)]
    else:
        results = [compare(args.series, i, args.detail) for i in args.takes]
    if not results:
        parser.error("No samples met the comparison requirements")
    with args.csv.open('x', newline='', encoding='utf-8') as file:
        writer = csv.DictWriter(file, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)
