"""Check transparent ownership and the final display stage of a VR audit.

The first check compares matched source buffers before any eye warp. The
second predicts the final colour from only the composed eye and seven saved
RGB coefficients. Neither check assumes a particular material, map or time.
"""
import argparse
import csv
from pathlib import Path

import numpy as np

from MeasureRender import rgb
from CompareWorld import surface_projection


def display(pixels, coefficients):
    c = pixels.astype(np.float32) / 255
    x = c - .4
    d = coefficients[6].copy()
    for k in range(3):
        a = x[..., k, None]
        d = d + a * (coefficients[k] + a * coefficients[k + 3])
    return np.rint(255 * np.clip(c + d, 0, 1)).astype(np.int16)


def analyze(folder, row, projection):
    index, _, _, width, height = row[:5].astype(int)
    shape = height, width

    def file(tag, ext='ppm', eye=0):
        return folder / f'{index:02}-{eye}-{tag}.{ext}'

    def plane(tag):
        return np.fromfile(file(tag, 'f32'), '<f4').reshape(shape)

    before, after, clean = [rgb(file(tag)) for tag in ('before', 'after', 'clean')]
    if any(a.shape != (*shape, 3) for a in (before, after, clean)):
        raise ValueError('Mismatched source dimensions')
    z = plane('depth') * row[5]
    raw = plane('coverage')
    accepted = plane('accepted')
    raw, native, slope, offset = surface_projection(raw, accepted, projection)
    changed = (np.abs(before-after).max(2) > 10)
    # Count strictly foreground draws independently in metres. Exclude
    # ambiguous equality in the two D32 steps nearest a support.
    metres = offset / np.where(raw != slope, raw - slope, 1)
    # A measured far plane belongs to the sky. The display test should
    # only reject visible traces of separated, finite foreground effects.
    directional = ((raw >= 1 - 2*np.finfo(np.float32).eps) & (raw <= 1)
                   & (abs((slope-1) + offset/row[5]) < 1e-6))
    native &= ~directional
    mask = changed & native & (metres > .08) & (metres < row[5]) & (metres < z)
    contact = mask & (z-metres <= np.maximum(.015, .001*z))
    sky = changed & ~directional & (z >= .998*row[5]) & (z <= 1.01*row[5])
    retained = np.abs(before-clean).max(2) > 5
    coeff = np.fromfile(file('display', 'f32'), '<f4').reshape(7, 4)[:, :3]
    if not np.isfinite(coeff).all():
        raise ValueError('Non-finite display transform')
    record = dict(pose=index, sequence=int(row[2]), native_front=int(mask.sum()),
                  foreground_retained=int((mask & retained).sum()),
                  near_contact=int(contact.sum()), contact_retained=int((contact & retained).sum()),
                  changed_sky=int(sky.sum()), sky_retained=int((sky & retained).sum()))
    pixels = different = maximum = late = 0
    for eye in (0, 1):
        if not file('composed', eye=eye).exists():
            if eye == 0 or index in (8, 10, 12):
                raise ValueError('Missing composed eye')
            continue
        composed = rgb(file('composed', eye=eye))
        # The optional cursor draws after colour grading. Compare the actual
        # colour target before the cursor, including for older recordings.
        graded = file('graded', eye=eye)
        final = rgb(graded if graded.exists() else file('final', eye=eye))
        err = np.abs(final-display(composed, coeff)).max(2)
        maximum = max(maximum, int(err.max()))
        different += int((err > 1).sum())
        pixels += err.size
        late += int((np.abs(composed-rgb(file('fx', eye=eye))).max(2) >= 7).sum())
    return dict(record, late_changes=late, tested_eye_pixels=pixels,
                display_error_over_one=different, peak_display_error=maximum)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--csv', type=Path)
    parser.add_argument('--strict', action='store_true')
    args = parser.parse_args()
    d = args.folder
    eyes = np.loadtxt(d / 'eyes.tsv', ndmin=2)
    metadata = np.loadtxt(d / 'coverage.tsv', ndmin=2)
    if (len(eyes) != 2 * len(metadata) or not np.array_equal(eyes[::2, 0], metadata[:, 0])
            or not np.array_equal(eyes[::2, [0, 2]], eyes[1::2, [0, 2]])
            or np.any(eyes[::2, 1] != 0) or np.any(eyes[1::2, 1] != 1)):
        raise ValueError('Unpaired eyes or unmatched coverage')
    records = [analyze(d, row, meta) for row, meta in zip(eyes[::2], metadata)
               if int(row[0]) in (0, 1, 2, 5, 8, 10, 12, 14, 15)]
    if not records:
        raise ValueError('No diagnostic poses')
    if args.csv:
        with args.csv.open('x', newline='') as handle:
            writer = csv.DictWriter(handle, fieldnames=records[0])
            writer.writeheader()
            writer.writerows(records)
    for key in list(records[0])[2:]:
        reduce = max if key == 'peak_display_error' else sum
        print(key, reduce(r[key] for r in records))
    if args.strict and any(r['sky_retained'] or r['foreground_retained']
                           or r['display_error_over_one'] for r in records):
        raise SystemExit('Check receiver ownership or display transfer')


if __name__ == '__main__':
    main()
