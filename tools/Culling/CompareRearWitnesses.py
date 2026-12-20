"""Compare two walks on identical old surface samples, separately for each eye.

    python -B work/deep/metrics/CompareRearWitnesses.py work/upstream/run6 work/upstream/run7 --keys 126

Both captures must have caster depth pairs. All depths are bias-corrected.
Fit each target independently, project the same tagged reference into each
view, and retain only old eye + pixel IDs surviving both reprojections.
Target pixels do not have to coincide. Surviving samples are weighted
equally and may differ from the full region, especially after large moves.
Counts are conditional depth checks. They cannot establish object identity,
material fidelity, real-time updates or a causal effect of a renderer change.
"""

import argparse
import json
from pathlib import Path

import numpy as np

import MeasureLightReach as light
import MeasureRegisteredRear as rear


def sample_run(root, key, ref):
    folder = root if root.name == "eyes" else root / "eyes"
    lines = (folder.parent / "trace.txt").read_text().splitlines()
    (angle, shift, meta), eyes = light.fit(folder, lines, key, ref)
    samples = {}
    for eye in "LR":
        scores, source = rear.score(ref[0][eye], eyes[eye], eye, angle, shift, with_indices=True)
        for name, rows in scores.items():
            # Preserve identity across runs, including the reference eye.
            ids = source[name] + (rear.W * rear.H if eye == "R" else 0)
            samples.setdefault(name, []).append(np.column_stack((ids, rows[:, 1], rows[:, 9],
                                                                 rows[:, 2], rows[:, 3] + rows[:, 4])).astype(np.int32))
    return meta, {name: np.concatenate(parts) for name, parts in samples.items()}


def compare(a, b):
    ids, ia, ib = np.intersect1d(a[:, 0], b[:, 0], assume_unique=True, return_indices=True)
    n = len(ids)
    result = dict(samples=n, a_samples=len(a), b_samples=len(b), left_samples=int((ids < rear.W*rear.H).sum()))
    if not n:
        return result
    pa, pb = a[ia, 1:].astype(bool), b[ib, 1:].astype(bool)
    if not all((row[:, [0, 2, 3]].sum(axis=1) == 1).all() for row in (pa, pb)):
        raise ValueError("Inconsistent depth classes")
    fields = ("match", "tight_center", "nearer", "missing")
    result.update(a_overlap_pct=round(100*n/len(a), 3), b_overlap_pct=round(100*n/len(b), 3),
                  a_pct=dict(zip(fields, (100*pa.mean(axis=0)).round(3).tolist())),
                  b_pct=dict(zip(fields, (100*pb.mean(axis=0)).round(3).tolist())),
                  missing_to_match=int(np.sum(pa[:, 3] & pb[:, 0])),
                  match_to_missing=int(np.sum(pa[:, 0] & pb[:, 3])))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("a", type=Path)
    parser.add_argument("b", type=Path)
    parser.add_argument("--reference", type=Path, default=rear.REFERENCE)
    parser.add_argument("--reference-key", type=int, choices=(62, 79, 93), default=79)
    parser.add_argument("--keys", type=int, nargs="+", choices=rear.KEYS + rear.FLANK_KEYS, default=(126,))
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    ref = rear.reference(args.reference, args.reference_key)
    out = dict(a=str(args.a), b=str(args.b), reference_key=args.reference_key, keys={})
    for key in args.keys:
        first, a = sample_run(args.a, key, ref)
        second, b = sample_run(args.b, key, ref)
        regions = {name: compare(a[name], b[name]) for name in a}
        out["keys"][key] = dict(a=first, b=second, regions=regions)
        if args.json:
            continue
        print(f"\nKey {key}, reference {args.reference_key}, A {args.a} at {first['travel_m']:.2f}m, "
              f"B {args.b} at {second['travel_m']:.2f}m")
        print("Region           shared   kept A%  kept B%  match A% match B%  tight A% tight B%  missing A% missing B%")
        for name, r in regions.items():
            if not r["samples"]:
                print(f"{name:15} no common support")
                continue
            av, bv = r["a_pct"], r["b_pct"]
            print(f"{name:15} {r['samples']:7} {r['a_overlap_pct']:8.2f} {r['b_overlap_pct']:8.2f}"
                  f" {av['match']:9.2f} {bv['match']:8.2f} {av['tight_center']:9.2f} {bv['tight_center']:8.2f}"
                  f" {av['missing']:11.2f} {bv['missing']:10.2f}")
    if args.json:
        print(json.dumps(out, indent=2))
    else:
        print("Matched source IDs only. Match uses 3x3 pixels at 2%, tight uses the central pixel at 0.5%.")
        print("Missing means farther or clear. Nearer samples may be occluded. Roof masks include wall sections.")


if __name__ == "__main__":
    main()
