"""Check paired GW2 VR audit captures with numpy and Pillow.

Each reported fraction measures depth support, never perceptual accuracy.
Optional tags refer to LitStereoTests --recheck outputs from identical inputs.
"""
import argparse
import csv
from pathlib import Path

import numpy as np
from PIL import Image


def rgb(path):
    with Image.open(path) as image:
        return np.asarray(image.convert('RGB'), dtype=np.int16)


def sample_depth(depth, shape):
    y, x = np.ogrid[:shape[0], :shape[1]]
    return depth[((y + .5) * depth.shape[0] / shape[0]).astype(int),
                 ((x + .5) * depth.shape[1] / shape[1]).astype(int)]


def rays(row, view):
    y, x = np.indices(view, dtype=np.float32)
    eye = np.stack([row[17] + (x + .5) * (row[18] - row[17]) / view[1],
                    row[20] + (y + .5) * (row[19] - row[20]) / view[0],
                    -np.ones_like(x)], axis=-1)
    q = row[10:13]
    return eye + 2 * np.cross(q, np.cross(q, eye) + row[13] * eye)


def measure_late_pass(folder, row):
    # The entire positive ray must be strictly above the source top plane.
    # This excludes apparent overscan caused by parallax near the observer.
    stem = f'{int(row[0]):02d}-{int(row[1])}-'
    before = folder / (stem + 'fx.ppm')
    if not before.is_file():
        return
    # Measure the actual late draws in the same colour space. A display
    # change across the eye says nothing about coverage outside the lens.
    composed = folder / (stem + 'composed.ppm')
    after = composed if composed.is_file() else folder / (stem + 'final.ppm')
    diff = np.abs(rgb(after) - rgb(before)).max(2)
    ray = rays(row, diff.shape)
    above = ((row[15] + row[7] * row[16] >= 0) &
             (ray[:, :, 1] + row[7] * ray[:, :, 2] > 0))
    print(stem[:-1], 'late pass changed pixels above desktop', int((above & (diff >= 7)).sum()),
          'of', int(above.sum()), 'rays outside, total changes', int((diff >= 7).sum()))


def inspect(folder, row, tags):
    i = int(row[0])
    def path(suffix):
        return folder / f'{i:02d}-0-{suffix}'

    if not path('depth.f32').is_file():
        return
    shape = int(row[4]), int(row[3])
    with Image.open(path('final.ppm')) as image:
        view = image.height, image.width
    def depth(name, size):
        return np.fromfile(path(name + '.f32'), dtype='<f4').reshape(size)

    source = depth('depth', shape)
    if path('reference-depth.f32').exists():
        ref = depth('reference-depth', view)
        solid = sample_depth(source, view)
        both = (solid > 0) & (solid < .998) & (ref > 0)
        agree = np.abs(ref * row[5] * solid - .08) < .0008
        print(i, 'neutral depth within 1%', int((both & agree).sum()), 'of', int(both.sum()))
    if path('before.ppm').exists() and path('particle-depth.f32').exists():
        pre = rgb(path('before.ppm'))
        delta = np.abs(pre - rgb(path('after.ppm')))
        # A premature background copy can still contain the clear colour
        # where depth already says there is a solid. Test the modal sky
        # colour separately per capture, with no map or fixed RGB match.
        # A flat backdrop or a real solid of that colour can also match.
        if path('clean.ppm').exists():
            sky_pixels = pre[::8, ::8][source[::8, ::8] >= .998]
            if len(sky_pixels):
                palette, counts = np.unique(sky_pixels, axis=0, return_counts=True)
                mode = palette[counts.argmax()]
                mask = ((source > 0) & (source < .998) & (delta.max(2) >= 7) &
                        np.all(pre == mode, axis=2))
                retained = mask & np.all(rgb(path('clean.ppm')) == mode, axis=2)
                print(i, 'solid pixels matching sky mode before, retained after separation',
                      int(mask.sum()), int(retained.sum()))
        sky = (source >= .998) & (delta.max(2) >= 7)
        z = depth('particle-depth', shape)
        hit = sky & (z > 0) & (z < 1)
        print(i, 'changed sky with source effect depth', int(hit.sum()), 'of', int(sky.sum()))
    if not tags or not all(path('recheck-' + tag + '.ppm').exists() for tag in tags):
        return
    # Back-project each eye sample and identify neighbours separated by
    # a source silhouette with a continuous eye-space receiver behind it.
    if not path('clean.ppm').exists():
        raise ValueError(f'Pose {i} has no separated source')
    z = depth('native-depth', view)
    ray = rays(row, view)
    pos = row[14:17] + ray * (.08 / np.maximum(z, 1.e-7))[:, :, None]
    axial = -pos[:, :, 2]
    uv = row[3:5] * (.5 + [.5, -.5] * pos[:, :, :2] /
                     np.maximum(.001, axial[:, :, None]) / row[6:8])
    a, b = uv.astype(int).transpose(2, 0, 1)
    valid = ((z > 0) & (axial > .08) & (axial < row[5]) &
             (a >= 1) & (a < shape[1]-1) & (b >= 1) & (b < shape[0]-1))
    src = source[b.clip(0, shape[0]-1), a.clip(0, shape[1]-1)] * row[5]
    # Native depth precedes dense recovery. Exclude overwritten pixels.
    post = depth('recheck-' + tags[-1], view)
    valid &= (z == post)
    seen = valid & (np.abs(axial - src) <= np.maximum(.015, .01 * axial))
    hidden = valid & (src > 0) & (src < .85 * axial)
    images = [rgb(path('recheck-' + tag + '.ppm')) for tag in tags]
    gaps = []
    for axis in (0, 1):
        for step in (-2, 2):
            def roll(arr):
                return np.roll(arr, step, axis)
            pairs = hidden & roll(seen) & (np.abs(roll(axial)-axial) < .02 * axial)
            if axis == 0:
                pairs[:2] = pairs[-2:] = False
            else:
                pairs[:, :2] = pairs[:, -2:] = False
            gaps.append(np.stack([im[pairs]-roll(im)[pairs] for im in images]))
    values = np.concatenate(gaps, axis=1)
    if values.shape[1]:
        print(i, 'edge pairs', values.shape[1],
              'mean absolute RGB difference', np.abs(values).mean((1, 2)).round(2),
              'mean channel spread', values.std(2).mean(1).round(2))
    else:
        print(i, 'no qualifying edges')


def check_temporal(folder, eyes, first, second, tags):
    # Compare hidden surfaces while the source camera is stationary.
    # World points are reconstructed in the common source frame and
    # projected into the second eye pose using its inverse orientation.
    cams = np.loadtxt(folder / 'camera.tsv', ndmin=2)
    def camera(i):
        return cams[cams[:, 0] == i, 1:-1][0]
    if not np.allclose(camera(first), camera(second), rtol=0, atol=1.e-5):
        raise ValueError('Temporal test requires the same source camera')
    def pose(i):
        row = eyes[(eyes[:, 0] == i) & (eyes[:, 1] == 0)][0]
        stem = f'{i:02d}-0-'
        def load(name):
            return rgb(folder / (stem + name + '.ppm'))
        raw = load('native')
        eye_z = np.fromfile(folder/(stem+'native-depth.f32'), '<f4').reshape(raw.shape[:2])
        src_z = np.fromfile(folder/(stem+'depth.f32'), '<f4').reshape(int(row[4]), int(row[3])) * row[5]
        resolved = np.fromfile(folder/(stem+'recheck-'+tags[-1]+'.f32'), '<f4').reshape(raw.shape[:2])
        eye_z[resolved != eye_z] = 0
        return row, raw, eye_z, src_z, [load('recheck-' + tag) for tag in tags]
    a, mat_a, da, sa, images_a = pose(first)
    b, mat_b, db, sb, images_b = pose(second)
    if not np.allclose(a[3:8], b[3:8]):
        raise ValueError('Source projection changed')
    y, x = np.nonzero(da > 0)
    rays = np.stack([a[17] + (x+.5)*(a[18]-a[17])/da.shape[1],
                     a[20] + (y+.5)*(a[19]-a[20])/da.shape[0], -np.ones_like(x)], axis=-1)
    def rotate(p, q, w):
        return p + 2*np.cross(q, np.cross(q,p) + w*p)
    pos = a[14:17] + rotate(rays,a[10:13],a[13]) * (.08/da[y,x])[:,None]
    axial = -pos[:,2]
    uv = (.5 + pos[:,:2] * [.5,-.5] / np.maximum(.001,axial[:,None]) / a[6:8]) * a[3:5]
    u, v = uv.astype(int).T
    valid = (axial>.08) & (axial<a[5]) & (u>0) & (u<a[3]-1) & (v>0) & (v<a[4]-1)
    p = rotate(pos-b[14:17],-b[10:13],b[13])
    sx, sy = (p[:,:2]/np.maximum(.001,-p[:,2:3])).T
    bx = ((sx-b[17])*db.shape[1]/(b[18]-b[17])).astype(int)
    by = ((b[20]-sy)*db.shape[0]/(b[20]-b[19])).astype(int)
    valid &= (p[:,2]<-.08) & (bx>=0) & (by>=0) & (bx<db.shape[1]) & (by<db.shape[0])
    uv_a = (y[valid],x[valid])
    uv_b = (by[valid],bx[valid])
    uv_s = (v[valid],u[valid])
    # Require matching receiver depth and comparable raw material, plus
    # a foreground object at least 15% closer in both source views.
    match = np.abs(db[uv_b]*-p[valid,2]-.08) < .0008
    match &= (np.abs(mat_a[uv_a] - mat_b[uv_b]).max(1) <= 3)
    for depth in (sa, sb):
        match &= (depth[uv_s]>0) & (depth[uv_s] < .85 * axial[valid])
    if not match.any():
        print(first, second, 'no common receiver samples')
        return
    diff = np.stack([(ia[uv_a] - ib[uv_b])[match] for ia,ib in zip(images_a,images_b)])
    print(first, second, 'points', int(match.sum()), 'mean absolute RGB change',
          np.abs(diff).mean((1,2)).round(2), 'channel spread', diff.std(2).mean(1).round(2),
          'p95 max', np.percentile(np.abs(diff).max(2), 95, axis=1).round(1))


def draw_accounting(folder, eyes, coverage):
    """Match every diagnostic record to the adopted stereo packet."""
    path = folder / 'draws.tsv'
    if not path.exists():
        return
    records = np.loadtxt(path, dtype=np.int64, ndmin=2)
    if records.shape != (len(eyes), 14) or not np.array_equal(records[:, :2], eyes[:, [0, 2]]):
        raise ValueError('Draw counts and displayed packets differ')
    if np.any(coverage[:, 1:4] < coverage[:, 2:5]):
        raise ValueError('Surface pipeline gained draws unexpectedly')
    unresolved = coverage[:, 3] - records[:, 8:12].sum(1)
    if np.any(unresolved < 0):
        raise ValueError('Counted a transparent draw twice')
    print('primary candidates, unknown, resolved, calibrated, all prepared, prepare failures',
          records[:, 2:8].sum(0))
    print('transparent fallback by state, missing material, preparation, native ready',
          records[:, 8:12].sum(0), 'unclassified', int(unresolved.sum()))
    print('late submissions (includes legacy overlays)', int(records[:, 12].sum()),
          'pairs with effect inputs', int(records[:, 13].sum()))
    if np.any(np.diff(records[:, 1]) < 0):
        print('Geometry sequence restarted. Omitting ambiguous sampled packet totals.')
        return records
    # Sampled data is separate from the pose totals. Exclude any captures
    # made after the last recorded pose while the game was closing.
    for name in ('budget', 'replay', 'boundaries'):
        path = folder / (name + '.tsv')
        if not path.is_file():
            continue
        sample = np.loadtxt(path, dtype=np.int64, ndmin=2)
        sample = sample[sample[:, 0] <= records[-1, 1]]
        if not len(sample):
            continue
        if name == 'boundaries':
            print('sampled background restarts', len(sample),
                  'early candidates and staged draws retired', sample[:, 1:3].sum(0))
        elif name == 'budget':
            print('peak scene bytes, overlay staging bytes, GPU tile bytes, image slots',
                  sample[:, 1:5].max(0), 'tile reuses', int(sample[:, 8].sum()))
            if sample.shape[1] >= 32:
                print('peak pixel programs and bytes', sample[:, 9:11].max(0),
                      'sampled missing program draws', int(sample[:, 11].sum()))
                print('sampled surface attempts, missing programs, unsupported, staged',
                      sample[:, 12:16].sum(0), 'texture losses by slot', sample[:, 16:32].sum(0))
        else:
            native = sample[sample[:, 6] == 1]
            fields = [3, 4, 5, 8] + ([9, 10] if native.shape[1] >= 11 else [])
            states = np.unique(native[:, fields], axis=0)
            print('sampled packets', len(np.unique(sample[:, 0])), 'prepared native draws', len(native),
                  'distinct blend and texture binding combinations', len(states))
    return records


def export_draws(path, records, coverage):
    if records is None:
        raise ValueError('A draw export requires draws.tsv from a current audit build')
    with path.open('x', newline='', encoding='utf-8') as stream:
        writer = csv.writer(stream)
        writer.writerow(('pose sequence primary_candidates unknown_primary primary_resolved '
                         'primary_calibrated prepared_combined primary_prepare_failures '
                         'surface_candidates stage_drops resolve_drops resolved_surfaces '
                         'depth_submissions unsupported_pipeline missing_material '
                         'preparation_fallback native_ready late_submissions has_effects').split())
        for row, (candidates, staged, resolved, depth) in zip(records, coverage[:, 1:5].astype(np.int64)):
            writer.writerow([*row[:8], candidates, candidates-staged, staged-resolved,
                             resolved, depth, *row[8:]])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--csv', type=Path, help='save per-pose draw counts to a new CSV file')
    parser.add_argument('--compare', nargs=2, metavar=('OLD', 'NEW'))
    parser.add_argument('--temporal', type=int, nargs=2, action='append', metavar=('FROM', 'TO'))
    parser.add_argument('--require-turn', action='store_true',
                        help='fail if the simulated revolution is missing or GW2 did not turn with it')
    parser.add_argument('--require-effects', action='store_true',
                        help='require paired effects and uninterrupted Geometry through the recorded poses')
    args = parser.parse_args()
    if args.temporal and not args.compare:
        parser.error('--temporal requires --compare')
    eyes = np.loadtxt(args.folder/'eyes.tsv', ndmin=2)
    left, right = eyes[::2], eyes[1::2]
    if (not len(eyes) or len(eyes) % 2 or not np.all(left[:, 1] == 0)
            or not np.all(right[:, 1] == 1) or not np.array_equal(left[:, [0, 2]], right[:, [0, 2]])):
        raise ValueError('Unpaired or out-of-order eyes')
    coverage = np.loadtxt(args.folder/'coverage.tsv', ndmin=2)
    if not np.array_equal(coverage[:, 0], left[:, 0]):
        raise ValueError('Missing coverage records')
    print('pairs', len(left), 'with submitted surfaces', int((coverage[:, 4] > 0).sum()))
    print('candidates, staged, resolved, submitted', coverage[:, 1:5].sum(0).astype(int))
    records = draw_accounting(args.folder, left, coverage)
    if (args.folder / 'draws.tsv').exists() and eyes.shape[1] >= 26:
        submitted = np.column_stack((left[:, 25], right[:, 25])).astype(np.int64)
        print('late submissions per eye including legacy overlays', submitted.sum(0),
              'poses with unequal counts', int((submitted[:, 0] != submitted[:, 1]).sum()))
        if np.any(submitted[:, 0] != submitted[:, 1]):
            raise ValueError('Stereo eyes submitted different numbers of late draws')
    if args.csv:
        export_draws(args.csv, records, coverage)
    turned = False
    if (args.folder/'motion.tsv').is_file():
        motion = np.loadtxt(args.folder/'motion.tsv', ndmin=2)
        turn = motion[motion[:, 1] == 20]
        if len(turn) > 1:
            yaw = np.degrees(np.unwrap(turn[:, [2, 4]], axis=0))
            total = yaw[-1]-yaw[0]
            print('sweep in degrees, requested and actual', total.round(2),
                  'elapsed seconds', round((turn[-1, 0]-turn[0, 0])/1000, 2))
            turned = abs(total[0]-360) < 1 and abs(total[1]-total[0]) < 10
        if not (args.folder/'drive.tsv').is_file():
            print('No drive records. Paired images alone do not verify game camera movement.')
    for row in left:
        inspect(args.folder, row, args.compare)
    if (args.folder/'native.tsv').is_file():
        for row in eyes:
            measure_late_pass(args.folder, row)
    for pair in args.temporal or []:
        check_temporal(args.folder, eyes, *pair, args.compare)
    if args.require_turn and not turned:
        raise SystemExit('Game camera revolution missing or incomplete')
    if args.require_effects and (records is None or np.any(np.diff(records[:, 1]) < 0)
                                 or not np.all(records[:, 13]) or not np.all(records[:, 12] > 0)):
        raise SystemExit('Geometry restarted or at least one recorded pose lacks active effects')


if __name__ == '__main__':
    main()
