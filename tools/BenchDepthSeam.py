"""Read-only TD-04 diagnostic. Compare a real composite to the matched surround.

All four layers must have passed TD-03. The metric is a spatial contrast
difference. It cannot measure motion, decide which scene is correct, or
substitute for a headset check. Nothing is written to the capture folder.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from BenchCenterProof import inspect


def summarize(data):
    # One row per adjacency. No RGB or image coordinates leave the process.
    if not len(data):
        return dict(edges=0)
    control, composite = data.T
    delta = composite - control   # both int16
    return dict(edges=len(data),
                controlMean=round(float(control.mean()), 3),
                compositeMean=round(float(composite.mean()), 3),
                addedMean=round(float(delta.mean()), 3),
                addedMedian=round(float(np.median(delta)), 3),
                addedP95=int(np.percentile(delta, 95, method="higher")),
                up16=int((delta >= 16).sum()), down16=int((delta <= -16).sum()))


def crossings(control, composite, inner, outer):
    """Nx2 array of maximum RGB steps [control, composite] at the same edges."""
    if (inner.shape != outer.shape or inner.ndim != 2 or
            control.shape != (*inner.shape, 3) or composite.shape != control.shape or
            control.dtype != np.uint8 or composite.dtype != np.uint8 or
            inner.dtype != np.bool_ or outer.dtype != np.bool_ or np.any(inner & outer)):
        raise ValueError("Malformed seam inputs")
    axes = []
    for axis in (0, 1):
        a = (slice(None, -1), slice(None)) if axis == 0 else (slice(None), slice(None, -1))
        b = (slice(1, None), slice(None)) if axis == 0 else (slice(None), slice(1, None))
        cut = (inner[a] & outer[b]) | (outer[a] & inner[b])
        def step(img):
            return np.abs(img[a][cut].astype(np.int16) - img[b][cut]).max(axis=1)
        axes.append(np.column_stack((step(control), step(composite))))
    return np.concatenate(axes)


def analyze(folder, *, observer=None):
    receipt = json.loads((folder / "stereo-ownership.json").read_text(encoding="utf-8-sig"))
    recorded = receipt["ownership"]
    if receipt.get("variant") != "tdcheck" or receipt.get("visualOnly", {}).get("images") != len(recorded):
        raise ValueError("Expected an untimed stereo receipt")
    result = []
    eyes = [[], []]

    def measure(row, plain, mixed, inner, outer):
        if len(result) >= len(recorded):
            raise ValueError("Unexpected extra sample")
        original = recorded[len(result)]
        m, e = row["mark"], row["eye"]
        if any(row[key] != original[key] for key in ("mark", "eye", "fileSha256")):
            raise ValueError(f"Stereo receipt mismatch at mark {m}, eye {e}")
        steps = crossings(plain, mixed, inner, outer)
        eyes[e].append(steps)
        if observer is not None:
            observer(row, plain, mixed, inner, outer)
        result.append(dict(mark=m, eye=e, angle=row["angle"], originGap=row["distance"],
                           **summarize(steps)))

    inspect(folder, strict_owner=True, on_classified=measure)
    if len(result) != len(recorded):
        raise ValueError("Incomplete set of stereo samples")
    pooled = [np.concatenate(samples) for samples in eyes]
    if not all(map(len, pooled)):
        raise ValueError("No measured seam in one or both eyes")
    return dict(revision=receipt["revision"], map=receipt["map"], orbit=receipt["orbit"],
                marks=result, eyes=[summarize(group) for group in pooled],
                all=summarize(np.concatenate(pooled)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="A completed local tdcheck take")
    args = parser.parse_args()
    print(json.dumps(analyze(args.directory), indent=2, allow_nan=False))
