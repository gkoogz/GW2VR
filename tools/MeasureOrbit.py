"""Compare the two camera origins for each recorded diagnostic stereo pair.

Use the directory containing pairs.tsv, frusta.tsv and orbit.tsv. The
control is the original GW2 position at the SAME sample. Angular alignment
is independent of the position test. Neither metric detects missing meshes.
"""
import argparse
from pathlib import Path

import numpy as np


def load(path, name):
    file = path / (name + ".tsv")
    data = np.genfromtxt(file, names=True, ndmin=1)
    keys = data.dtype.names
    if not len(data) or not all(np.isfinite(data[k]).all() for k in keys):
        raise ValueError(f"empty or nonfinite data in {file}")
    return data


def points(table, keys):
    return np.column_stack([table[k] for k in keys.split()])


def measure(pairs, views, orbit):
    for table in (views, orbit):
        if any(not np.array_equal(table[k], pairs[k]) for k in ("tick", "seq")):
            raise ValueError("mismatched stereo samples")
    if np.any(np.diff(pairs["ms"]) <= 0):
        raise ValueError("non-increasing display time")
    use = orbit["applied"] == 1
    # Do not bridge a missing sample or a long gap when measuring steps.
    adjacent = use[1:] & use[:-1] & (np.diff(pairs["ms"]) <= 100)
    if not adjacent.any():
        raise ValueError("no adjacent corrected samples")
    yaw = pairs["yaw"] + pairs["desk"]
    pitch = pairs["pitch"]
    native = points(orbit, "nativeX nativeY nativeZ")
    placed = points(pairs, "x y z")
    target = points(views, "avatarX avatarY avatarZ")
    side = orbit["side"]
    if "reach" in orbit.dtype.names:
        radius = orbit["reach"]
        height = orbit["rise"]
        bottom = np.minimum(0, native[:, 1] - target[:, 1])
        drop = np.minimum(radius * np.sin(np.clip(pitch, *np.radians([-60, 55]))),
                          height - bottom)
        back = np.sqrt(np.maximum(0, radius ** 2 - drop ** 2))
        height = height - drop
        model = "full"
    else:
        # The first horizontal-only diagnostic recorded the projected arm.
        back, height = orbit["back"], orbit["height"]
        model = "horizontal"
    target[:, 0] += np.sin(yaw) * back + np.cos(yaw) * side
    target[:, 1] += height
    target[:, 2] += -np.cos(yaw) * back + np.sin(yaw) * side
    # The native fallback at near-vertical pitch deliberately relaxes the
    # correction. Exclude the transition region from the ideal-pivot check.
    regular = use & (np.abs(np.cos(pitch)) >= .25)
    if not regular.any():
        raise ValueError("all poses near a pole")

    def norm(v):
        return np.linalg.norm(v, axis=1)

    metrics = {}
    for label, pos in (("native", native), ("placed", placed)):
        metrics[label + " pivot error m"] = norm(pos - target)[regular]
        metrics[label + " step m"] = norm(np.diff(pos, axis=0))[adjacent]
    for label, key in (("source", "sy"), ("scene", "cy")):
        angle = yaw - pairs[key]
        metrics[label + " yaw deg"] = np.abs(np.degrees(np.arctan2(np.sin(angle), np.cos(angle))))
    metrics["scene age ms"] = pairs["sceneAge"]
    return model, metrics, int(use.sum()), int(regular.sum()), int(adjacent.sum())


def compare(path):
    pairs, views, orbit = (load(path, n) for n in ("pairs", "frusta", "orbit"))
    model, metrics, placed, checked, adjacent = measure(pairs, views, orbit)
    print(f"{path} ({model}), {len(pairs)} pairs, {len(np.unique(pairs['seq']))} scenes, "
          f"{placed} placed, {checked} checked, {adjacent} adjacent")
    print(f"{'metric':<24}    median        p95       peak")
    for name, values in metrics.items():
        median, p95, peak = np.percentile(values, [50, 95, 100])
        print(f"{name:<24}{median:10.5f} {p95:10.5f} {peak:10.5f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    for folder in parser.parse_args().folders:
        compare(folder)
