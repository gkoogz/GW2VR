"""Read only camera-matched pairs. Never mistake these for stereo timings."""
from argparse import ArgumentParser
import csv
from pathlib import Path
import sys
import numpy as np

from MotionEdges import fields, plane


def compare(path):
    pairs = []
    with path.open("rb") as stream:
        magic, version, fmt, at = fields(stream, 4)
        if magic != b"GW2MATCH" or version != b"1" or int(fmt) not in (29, 91) or not 0 < float(at) <= 31:
            raise ValueError("Expected a matched-view experiment")
        for _ in range(2):
            w, h, has_solid = map(int, fields(stream, 3))
            poses = np.array([fields(stream, 11), fields(stream, 11)], dtype=float)
            if has_solid not in (0, 1) or not np.isfinite(poses).all():
                raise ValueError("Malformed camera")
            pose = poses[0]
            if abs(np.linalg.norm(pose[3:7])-1) > .005 or pose[7] >= pose[8] or pose[9] >= pose[10]:
                raise ValueError("Invalid render view")
            rgba = plane(stream, w, h, "<u4").view(np.uint8).reshape(h,w,4)
            z = plane(stream, w, h, "<f2")
            solid = plane(stream, w, h, "<f2") if has_solid else None
            pairs.append((pose,rgba,z,solid))
        if stream.read(4) != b"END":
            raise ValueError("Missing trailer or unaccounted data")
    (eye,a,za,sa), (trial,b,zb,sb) = pairs
    if not np.array_equal(eye,trial) or a.shape != b.shape or (sa is None) != (sb is None):
        raise ValueError("Camera, size or layer set differs")
    def changed(x, y):
        return int(np.count_nonzero(x != y))
    # Read the HUD-free surface in bands to keep scratch below 4 MiB.
    summary = np.zeros(256, dtype=np.int64)
    for y in range(0, h, 64):
        block = slice(y, y+64)
        d = np.abs(a[block,:,:3].astype(np.int16) - b[block,:,:3]).max(axis=2)
        summary += np.bincount(d.ravel(), minlength=256)
    return dict(file=path.name, second=round(float(at),3), pixels=w*h, changed=w*h-int(summary[0]),
                overOne=int(summary[2:].sum()), overFour=int(summary[5:].sum()),
                peak=int(np.flatnonzero(summary)[-1]), alpha=changed(a[:,:,3],b[:,:,3]),
                depth=changed(za.view("<u2"),zb.view("<u2")),
                solid=changed(sa.view("<u2"),sb.view("<u2")) if has_solid else 0)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    opts = parser.parse_args()
    writer = None
    for path in opts.files:
        row = compare(path)
        if writer is None:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(row), lineterminator="\n")
            writer.writeheader()
        writer.writerow(row)
