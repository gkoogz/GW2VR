"""Report late scene-colour rewrites without any scene or shader IDs.

Run on the directory containing late-N.tsv, late-N.rgba and the two eye
stage controls. Rows are samples, not pixel counts for the entire image.
A reset can be intentional. Inspect the draw and the game image before
concluding that a material is broken.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from CompareWorld import image


def original_comparison(folder, pose, threshold, height, width, y, samples, complete):
    """Sample the same desktop texel centres as seedPS. Reference runs
    immediately after the opaque scene readers, before late effects.
    """
    before = image(folder / f"{pose:02d}-0-before.ppm")
    after = image(folder / f"{pose:02d}-0-after.ppm")
    if before.shape != after.shape:
        raise ValueError("Original source images differ in size")
    sy = ((y * 2 + 1) * before.shape[0] // (height * 2))
    sx = ((np.arange(width) * 2 + 1) * before.shape[1] // (width * 2))
    incident = before[sy[:, None], sx]
    truth = after[sy[:, None], sx]

    def changed(a, b):
        return np.max(np.abs(a.astype(np.int16) - b), axis=-1) > threshold

    game = changed(incident, truth)
    result = dict(sample_count=int(game.size), game_changes=int(game.sum()),
                  initial_differences=int(changed(incident, samples[0]).sum()))
    if complete:
        recorded = changed(incident, samples[-1])
        mismatch = changed(truth, samples[-1])
        result.update(missing=int((game & ~recorded & mismatch).sum()),
                      unexpected=int((~game & recorded & mismatch).sum()),
                      different=int((game & recorded & mismatch).sum()),
                      mismatched=int(mismatch.sum()))
    return result


def load_trace(base):
    lines = base.with_suffix(".tsv").read_text(encoding="utf8").splitlines()
    if not lines or not lines[0].startswith("start ") or not lines[-1].startswith("end "):
        raise ValueError("Incomplete late draw trace")
    width, height, rows, fmt = map(int, lines[0].split()[1:])
    frames, draws = map(int, lines[-1].split()[1:])
    if not (0 < width <= 4096 and 0 < rows <= height <= 16384 and 1 <= frames <= 512):
        raise ValueError("Invalid sample extent")
    raw = base.with_suffix(".rgba")
    size = width * rows * 4 * frames
    if not (fmt in (27, 28, 29, 87, 90, 91) and raw.stat().st_size == size <= 64 << 20):
        raise ValueError("Invalid sample format or length")
    records = [line.split() for line in lines[1:-1] if line.startswith("draw ")]
    if len(records) != frames - 1 or draws < len(records):
        raise ValueError("Missing draw records")
    samples = np.memmap(raw, np.uint8, "r", shape=(frames, rows, width, 4))[..., :3]
    if fmt >= 87:
        samples = samples[..., ::-1]
    return width, height, rows, fmt, draws, records, samples


def depth_comparison(base, trace, threshold):
    """Count the *contribution* of each draw in each pass separately.
    A larger count alone is not evidence that the output is more accurate.
    """
    previous = load_trace(base)
    width, height, rows, fmt, draws, records, eye = trace
    if previous[:-1] != trace[:-1] or not np.array_equal(previous[-1][0], eye[0]):
        raise ValueError("Depth comparison needs identical draw order, formats and initial colour")
    raw = previous[-1]

    def changed(a, b):
        return np.max(np.abs(a.astype(np.int16) - b), axis=-1) > threshold

    results = []
    for i, record in enumerate(records, 1):
        if not int(record[10]) & (1 << 12):
            continue
        old = changed(raw[i], raw[i - 1])
        new = changed(eye[i], eye[i - 1])
        results.append(dict(draw=i, elements=int(record[3]), prior=int(old.sum()),
                            current=int(new.sum()), added=int((new & ~old).sum()),
                            lost=int((old & ~new).sum())))
    report = dict(draws=results, newly_active=sum(r["prior"] == 0 < r["current"] for r in results),
                  newly_inactive=sum(r["current"] == 0 < r["prior"] for r in results))
    if draws == len(records):
        report["final_differences"] = int(changed(raw[-1], eye[-1]).sum())
    return report


def audit(folder, pose=11, threshold=5, original=False, compare_depth=False):
    if not 0 <= threshold <= 254 or not 0 <= pose <= 999:
        raise ValueError("Invalid threshold or pose")
    base = folder / (f"original-{pose}" if original else f"late-{pose}")
    if original and compare_depth:
        raise ValueError("Depth comparison is specific to the eye")
    trace = load_trace(base)
    width, height, rows, _, draws, records, samples = trace
    y = (np.arange(rows) * 2 + 1) * height // (2 * rows)
    complete = draws == len(records)
    for stage, frame in (() if original else (("fx", 0), ("composed", -1))):
        if frame and not complete:
            continue
        control = image(folder / f"{pose:02d}-0-{stage}.ppm")
        if control.shape != (height, width, 3) or not np.array_equal(control[y], samples[frame]):
            raise ValueError(f"{stage} control differs from the measured eye")
    readers = []
    for index, row in enumerate(records, 1):
        if len(row) < 16 or int(row[1]) != index:
            raise ValueError("Missing or out-of-order draw")
        if not int(row[10]) & (1 << 14):
            continue
        before = samples[index - 1].astype(np.int16)
        after = samples[index]
        changed = np.max(np.abs(after - before), axis=-1) > threshold
        reset = changed & np.all(after == samples[0], axis=-1)
        version = next((int(s[8:]) for s in row[16:] if s.startswith("version=")), 0)
        readers.append(dict(draw=index, elements=int(row[3]), version=version,
                            blend=[int(row[8]), int(row[9])],
                            changed=int(changed.sum()), exact_reset=int(reset.sum())))
    result = dict(pose=pose, eye="original" if original else "left", complete=complete, draws=draws,
                measured=len(records), rows=rows, threshold=threshold,
                changed=sum(r["changed"] for r in readers),
                exact_reset=sum(r["exact_reset"] for r in readers), readers=readers)
    if original:
        result["comparison"] = original_comparison(folder, pose, threshold, height, width,
                                                   y, samples, complete)
    if compare_depth:
        result["depth"] = depth_comparison(folder / f"control-{pose}", trace, threshold)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--pose", type=int, default=11)
    parser.add_argument("--original", action="store_true",
                        help="Compare the original-camera material replay with the actual game")
    parser.add_argument("--compare-depth", action="store_true",
                        help="Measure changes with the same pose and a depth-control pass")
    parser.add_argument("--threshold", type=int, default=5)
    print(json.dumps(audit(**vars(parser.parse_args())), indent=2))
