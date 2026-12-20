"""Compare the walk simulator's raw P6 captures. Requires NumPy."""
from pathlib import Path
import sys

import numpy as np

def ppm(folder, i, eye):
    path = folder / f"pose{i}-{eye}.ppm"
    magic, size, span, raw = path.read_bytes().split(b"\n", 3)
    if magic != b"P6" or span != b"255":
        raise ValueError(f"Unsupported capture {path}")
    w, h = map(int, size.split())
    return np.frombuffer(raw, dtype=np.uint8).reshape(h, w, 3).astype(np.int16)


def compare(folder, base, kept):
    before = np.stack([ppm(folder, base, s) for s in "LR"])
    after = np.stack([ppm(folder, kept, s) for s in "LR"])
    a, b = (np.max(image, -1) == 0 for image in (before, after))
    changed = np.max(np.abs(after - before), -1) > 8
    print(f"{base:2} / {kept:2}    {100*a.mean():6.3f}%   {100*b.mean():6.3f}%   "
          f"{100*changed.mean():6.3f}%   {100*(a & ~b).mean():6.3f}%")


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    print("poses     black before / after / changed / holes now nonblack")
    for first, history, step in ((42, 46, 1), (50, 54, 3)):
        for i in range(4):
            compare(folder, first+i, history+step*i)
    for i in range(12):
        left, right = (ppm(folder, i+54, s) for s in "LR")
        changed = (np.max(np.abs(left-right), -1) > 8).mean()
        print(f"{i*30:03} degrees, L/R changed {100*changed:.3f}%")
    for s in "LR":
        print(f"{s} full turn identical", np.array_equal(ppm(folder, 54, s), ppm(folder, 66, s)))
