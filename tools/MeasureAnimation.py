"""Inspect motion cadence from the local GW2VR stereo simulator, with no game files."""

import argparse
import json
import math
import statistics
from pathlib import Path


def rows(path, widths):
    with path.open(encoding="ascii") as stream:
        for line_no, line in enumerate(stream, 1):
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            try:
                row = tuple(map(int, line.split()))
            except ValueError as err:
                raise ValueError(f"{path.name} line {line_no} has non-integer fields") from err
            if len(row) not in widths or min(row) < 0:
                raise ValueError(f"Invalid {path.name} line {line_no}")
            yield row


def rate(n, span):
    return round(1000 * n / span, 2) if span > 0 else None


def fraction(n, count):
    return round(n / count, 4) if count else None


def age(samples):
    x = sorted(samples)
    return dict(median=statistics.median(x), p95=x[math.ceil(.95 * len(x)) - 1]) if x else None


def sequence(keys, span):
    distinct = len(set(keys))
    return dict(distinct=distinct, hz=rate(max(0, distinct - 1), span),
                reversals=sum(x > y for x, y in zip(keys, keys[1:])))


def draw_sample(sample, packed):
    """Decode original and extended animation-eyes columns."""
    draw = (packed & 65535) >> 1
    if packed < 65536:
        if packed & 1:
            return draw, (sample[8], sample[4]), sample[9], False
        return draw, (sample[2], 1), sample[1], False
    gap = ((packed >> 16) & 255) - 1
    scene, ordinal = sample[8] - ((packed >> 24) & 1), packed >> 25
    when = sample[9] - gap
    # The captured body may advance on the same mesh for longer.
    # Only the retained row gap is encoded here (AnimationFrame.bodySpan).
    if (not packed & 1 or not 0 <= gap <= 240 or not sample[1] <= when <= sample[0] or
            scene < sample[2] or not 1 <= ordinal <= 0xffffffff or
            (scene, ordinal) >= (sample[8], sample[4])):
        raise ValueError("Invalid retained animation binding")
    return draw, (scene, ordinal), when, True


def skin_interval(row):
    """Use the bindings consumed by the eyes, including held rows.

    A sparse packet may update only rigid meshes. Counting its time as
    the pose then invents an advance and a rewind at the next handoff.
    Old traces lack individual IDs and can only report packet timing.
    """
    if len(row) == 10:
        sample = ((row[8], row[4]), row[9]) if row[7] else ((row[2], 1), row[1])
        return sample, None
    used = [draw_sample(row, packed)[1:3] for packed in row[10:]]
    return max(used), min(t for _, t in used)


def binding_cadence(eyes):
    """Measure consecutive uses of the same draw inside one complete scene."""
    if not eyes or any(len(s) != 10 + s[6] for s in eyes):
        return None
    last = {}
    scene = None
    changes = lost = retained = retained_pairs = observed = 0
    backwards = []
    for row in eyes:
        if row[2] != scene:
            last = {}
            scene = row[2]
        current = {}
        rewound = held = False
        for packed in row[10:]:
            draw, key, when, kept = draw_sample(row, packed)
            if draw in current:
                raise ValueError("Duplicate draw in one stereo pair")
            current[draw] = (key, when)
            observed += 1
            retained += kept
            held |= kept
            if draw in last:
                old_key, old_time = last[draw]
                changes += key != old_key
                if when < old_time:
                    backwards.append(old_time - when)
                    rewound = True
        lost += rewound
        retained_pairs += held
        last = current
    return dict(samples=observed, changes=changes, older_bindings=len(backwards),
                pairs_with_older_bindings=lost, backward_ms=age(backwards),
                held_bindings=retained, pairs_with_held_bindings=retained_pairs)


def track_shapes(path, eyes, shapes, span):
    # Only follow unique local shape labels that also occur in the
    # full capture. Identical meshes are not a persistent actor ID.
    wanted = set(shapes)
    identity = {}
    for row in rows(path / "structure.tsv", (16,)):
        if row[2] in wanted and row[3] == 1 and row[9] & 8:
            identity[row[0], row[1]] = row[2]
    seen = {n: [] for n in wanted}
    for sample in eyes:
        if len(sample) != 10 + sample[6]:
            raise ValueError("Per-draw tracking requires the extended simulator trace")
        for packed in sample[10:]:
            draw, key, _, _ = draw_sample(sample, packed)
            shape = identity.get((sample[2], draw))
            if shape is not None:
                seen[shape].append(key)
    return {k: dict(pairs=len(v), coverage=fraction(len(v), len(eyes)), **sequence(v, span))
            for k, v in seen.items()}


def report(path, skip=5, shapes=()):
    """Compare eye submissions, never infer that a pose affected visible pixels."""
    raw = rows(path / "animation-eyes.tsv", range(10, 1035))
    count = 0
    eyes = []
    for a in raw:
        b = next(raw, None)
        if (b is None or a[3] != 0 or b[3] != 1 or a[:3] != b[:3] or a[4:] != b[4:]):
            raise ValueError(f"Unpaired or inconsistent eyes at pair {count + 1}")
        if a[7] > min(a[5], a[6]) or a[0] < a[1] or (a[7] and not
                (a[8] in (a[2], a[2]+1) and a[4] and a[1] <= a[9] <= a[0])):
            raise ValueError(f"Inconsistent timing or draw counts at pair {count + 1}")
        if len(a) > 10 and (len(a) != 10+a[6] or sum(n & 1 for n in a[10:]) != a[7]):
            raise ValueError(f"Truncated per-draw trace at pair {count + 1}")
        count += 1
        if a[2] > skip:
            eyes.append(a)
    if (len(eyes) < 2 or eyes[0][0] == eyes[-1][0] or
            any(a[0] > b[0] or a[2] > b[2] for a, b in zip(eyes, eyes[1:]))):
        raise ValueError("Expected a single continuous stereo run")
    span = eyes[-1][0] - eyes[0][0]
    # Ordinal 1 is the full scene. It may already have been shown in
    # the prior scene. Count that only once, regardless of scene adoption.
    skinned = [s for s in eyes if s[6]]
    intervals = [skin_interval(row) for row in skinned]
    keys = [newest[0] for newest, _ in intervals]
    oldest = [row[0] - low for row, (_, low) in zip(skinned, intervals) if low is not None]
    out = dict(pairs_checked=count, pairs=len(eyes), duration_ms=span,
               pairs_hz=rate(len(eyes)-1, span),
               full_scenes=sequence([s[2] for s in eyes], span),
               pose_samples=sequence(keys, span),
               bindings=binding_cadence(skinned),
               scene_age_ms=age([s[0] - s[1] for s in eyes]),
               pose_age_ms=age([s[0] - newest[1] for s, (newest, _) in zip(skinned, intervals)]),
               oldest_skin_age_ms=age(oldest),
               per_draw_pairs=len(oldest),
               refreshed_skin_fraction=fraction(sum(s[7] for s in eyes), sum(s[6] for s in eyes)))
    if shapes:
        out["shapes"] = track_shapes(path, eyes, shapes, span)
    if (path / "residency.tsv").exists():
        meshes = list(rows(path / "residency.tsv", (7,)))
        if any(row[4] > row[3] or row[2] > row[1] for row in meshes):
            raise ValueError("Impossible transfer counters")
        saved = sum(r[4] for r in meshes)
        out["mesh_transfers"] = dict(
            captures=len(meshes), eligible_bytes_skipped=fraction(saved, sum(r[3] for r in meshes)),
            mean_mib_skipped=round(saved / (1048576 * len(meshes)), 2) if meshes else None)
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eyes", type=Path)
    parser.add_argument("--skip", type=int, default=5, help="Ignore scenes through this number for timing")
    parser.add_argument("--shape", type=int, action="append", default=[],
                        help="Follow a unique shape label from structure.tsv (may be repeated)")
    args = parser.parse_args()
    print(json.dumps(report(args.eyes, args.skip, args.shape), indent=2))
