"""Rank straight depth breaks in local motion captures. Reads no color pixels."""
import argparse
import math
from pathlib import Path
import re

import numpy as np


def fields(stream, count):
    raw = stream.readline(192)
    if not raw.endswith(b"\n") or len(raw.split()) != count:
        raise ValueError("Bad capture header")
    return raw.split()


def plane(stream, w, h, dtype):
    if not (2 <= w <= 1900 and 2 <= h <= 1900):
        raise ValueError("Outside the MotionSight/Layers dimension limits")
    data = np.fromfile(stream, dtype=dtype, count=w * h)
    if data.size != w * h:
        raise ValueError("Truncated capture")
    if data.dtype.kind == "f" and (not np.all(np.isfinite(data)) or np.any(data < 0)):
        raise ValueError("Invalid reversed depth")
    return data.reshape(h, w)


def layer(path, ids=False):
    with path.open("rb") as stream:
        w, h, fmt = map(int, fields(stream, 3))
        if fmt not in ((42,) if ids else (39, 41)):
            raise ValueError("Wrong depth or coverage format")
        array = plane(stream, w, h, "<u4" if ids else "<f4")
        if stream.read(1):
            raise ValueError("Trailing layer data")
        return array


def sight(path):
    eyes = []
    with path.open("rb") as stream:
        magic, version, fmt, seconds = fields(stream, 4)
        if (magic != b"GW2STEREO" or version != b"1" or int(fmt) not in (29, 91)
                or not math.isfinite(float(seconds))):
            raise ValueError("Wrong stereo capture")
        for _ in range(2):
            w, h, clear = map(int, fields(stream, 3))
            if clear not in (0, 1) or not (2 <= w <= 1900 and 2 <= h <= 1900):
                raise ValueError("Bad eye header")
            for _ in range(2):
                if not all(math.isfinite(float(x)) for x in fields(stream, 11)):
                    raise ValueError("Bad eye pose")
            stream.seek(w * h * 4, 1)
            eyes.append(plane(stream, w, h, "<f2").astype(np.float32))
            if clear:
                stream.seek(w * h * 2, 1)
        if stream.read(4) != b"END":
            raise ValueError("Missing or invalid stereo trailer")
    return eyes


def peak(depth, axis, mesh=None, filled=None):
    """Report the largest single-direction jump between adjacent rows or columns."""
    d = depth if axis == "row" else depth.T
    rising = d[1:] > 2 * d[:-1] + .0002
    falling = d[:-1] > 2 * d[1:] + .0002
    counts = np.stack((rising.sum(axis=1), falling.sum(axis=1)))
    direction, j = np.unravel_index(counts.argmax(), counts.shape)
    jumped = (falling if direction else rising)[j]
    value = int(counts[direction, j])
    row = int(j + 1 - direction)
    # A layer with no jumps has no hot coordinate.
    report = [axis, row if value else "-", value, d.shape[1]]
    if mesh is not None and filled is not None:
        if mesh.shape != depth.shape or filled.shape != depth.shape:
            raise ValueError("Layer extents differ")
        m = mesh if axis == "row" else mesh.T
        ids = filled if axis == "row" else filled.T
        near = m[row]
        far = m[j + direction]
        present = near > 2 * far + .0002
        won = ids[row] != 0
        report += [int((jumped & present).sum()), int((jumped & won).sum()),
                   int((jumped & won & ~present).sum())]
    else:
        report += ["-", "-", "-"]
    return report


def measure(path):
    match = re.fullmatch(r"(depth-[0-9]{2})-mesh\.bin", path.name)
    if match:
        def data(name):
            return layer(path.with_name(match[1] + "-" + name + ".bin"), name == "filled")
        mesh, filled = data("mesh"), data("filled")
        groups = [("mesh", mesh), ("lit", data("lit")), ("final", data("final"))]
    else:
        mesh = filled = None
        groups = list(zip(("left", "right"), sight(path)))
    return [[name] + peak(d, a, mesh, filled) for name, d in groups for a in ("row", "col")]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, nargs="+", help="sight pair or depth-NN-mesh.bin and its sibling layers")
    args = parser.parse_args()
    print("case pass axis nearer_line jumps span present_in_mesh recovery_id recovered_new_jump")
    for i, path in enumerate(args.input, 1):
        for sample in measure(path):
            print(i, *sample)
