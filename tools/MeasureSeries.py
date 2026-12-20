"""Compare complete 12-pose simulator takes, keeping absent depth in the denominator."""
from pathlib import Path
import argparse
import csv
import numpy as np
from PIL import Image
from MeasureRender import sample_depth


def summarize(d):
    def load(name):
        return np.loadtxt(d / (name + '.tsv'), ndmin=2)

    a, b, c, t, eyes = map(load, ('draws', 'coverage', 'camera', 'native', 'eyes'))
    poses = [0, 1, 2, 8, 10, 12, 14, 15, 16, 17, 18, 19]
    if not all(np.array_equal(x[:, 0], poses) for x in (a, b, c, t)):
        raise ValueError(f'{d} missing or reordered poses')
    left, right = (eyes[eyes[:, 1] == k] for k in (0, 1))
    for eye, x in enumerate((left, right)):
        if not np.array_equal(x[:, :3:2], a[:, :2]):
            raise ValueError(f'{d} unmatched eye sequences')
        for pose in poses:
            with Image.open(d / f'{pose:02}-{eye}-final.ppm') as image:
                image.load()
    if not np.all(np.diff(a[:, 1]) > 0):
        raise ValueError(f'{d} missing fresh scene captures')
    span = np.ptp(np.degrees(np.unwrap(np.arctan2(-c[:, 2], c[:, 4]))))
    hits = solid_count = samples = 0
    coverage = []
    for r in left:
        stem = f'{int(r[0]):02}-0-'
        ref = d / (stem + 'reference-depth.f32')
        if r[0] not in (0, 1, 2, 8, 10, 12, 14, 15):
            continue
        with Image.open(d / (stem + 'reference.ppm')) as im:
            shape = im.height, im.width
        z = np.fromfile(ref, '<f4').reshape(shape)
        raw = np.fromfile(d / (stem + 'depth.f32'), '<f4').reshape(int(r[4]), int(r[3]))
        src = sample_depth(raw, shape)
        valid = (src > 0) & (src < .998)
        agree = valid & (z > 0) & (np.abs(z * r[5] * src - .08) < .0008)
        hits += int(agree.sum())
        solid_count += int(valid.sum())
        samples += 1
        coverage.append(100 * agree.sum() / max(1, valid.sum()))
    if not solid_count or not np.ptp(t[:, 7]) or not b[:, 1].sum():
        raise ValueError(f'{d} missing depth, timing or surface candidates')
    return dict(take=d.name, label=(d / 'ready').read_text().strip(), camera_span_deg=round(span, 1),
                full_turn=bool(span >= 350),
                pairs=len(a), pairs_with_fx=int(a[:, 13].sum()), mismatched_late_pairs=int(np.count_nonzero(left[:, 25] != right[:, 25])),
                depth_poses=samples, source_depth_pixels=solid_count, depth_matches=hits,
                depth_match_pct=round(100 * hits / solid_count, 2), worst_depth_pct=round(min(coverage), 2),
                primary=int(a[:, 2].sum()), unknown=int(a[:, 3].sum()), calibrated=int(a[:, 5].sum()),
                candidates=int(b[:, 1].sum()), staging_drops=int((b[:, 1]-b[:, 2]).sum()),
                native_ready=int(a[:, 11].sum()), native_pct=round(100 * a[:, 11].sum() / b[:, 1].sum(), 2),
                scene_hz=round(np.ptp(a[:, 1]) * 1000 / np.ptp(t[:, 7]), 2))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('series', type=Path)
    p.add_argument('output', type=Path)
    args = p.parse_args()
    rows = [summarize(d) for d in sorted(args.series.iterdir()) if (d / 'complete').is_file()]
    if not rows:
        p.error('No completed captures')
    with args.output.open('x', newline='', encoding='utf-8') as fp:
        writer = csv.DictWriter(fp, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


if __name__ == '__main__':
    main()
