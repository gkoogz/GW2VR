"""Compare two --study-sky runs on the same archived stereo poses.

Keep each stdout transcript beside its masks as TAG.log. Only paired poses
with matching dimensions, depth masks and finite-color checksums are usable.
The aperture signal measures support for sky. It cannot certify final color.
"""

import argparse
from collections import Counter
import csv
from pathlib import Path
import re
import sys


RESULT = re.compile(r"Sky (\d\d)-0-([01]) (\d+) clear, (\d+) unresolved, (\d+) partial, finite ([0-9a-f]+)\.")
TAG = re.compile(r"[a-zA-Z0-9_-]+")
FIELDS = ("group", "pose", "eye", "edge", "finite", "open_before", "partial_before", "other_before",
          "open_after", "partial_after", "other_after", "changed", "lost_full", "finite_hash_match")


def read_log(root, tag):
    if not TAG.fullmatch(tag):
        raise ValueError("Expected a simple run tag")
    data = (root / (tag + ".log")).read_bytes()
    # PowerShell's native stdout redirection can use UTF-16.
    lines = data.decode("utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig")
    result = {}
    for line in lines.splitlines():
        if not line.startswith("Sky "):
            continue
        row = RESULT.fullmatch(line)
        if not row:
            raise ValueError("Malformed sky record")
        key = int(row[1]), int(row[2])
        if key in result:
            raise ValueError("Repeated pose or eye")
        result[key] = tuple(map(int, row.groups()[2:5])), int(row[6], 16)
    if not result or any((i, 1-side) not in result for i, side in result):
        raise ValueError("Both eyes of every pose are required")
    return result


def mask(root, tag, key, expected):
    import numpy as np

    i, side = key
    name = root / f"{i:02d}-0-recheck-{tag}-{side}.pgm"
    with name.open("rb") as f:
        if f.readline(16) != b"P5\n":
            raise ValueError("Expected a binary PGM")
        w, h = map(int, f.readline(40).split())
        if w != h or not 32 <= w <= 4096 or f.readline(16) != b"255\n":
            raise ValueError("Invalid coverage dimensions or maximum")
        pixels = np.frombuffer(f.read(w*h+1), dtype=np.uint8)
    if pixels.size != w*h:
        raise ValueError("Wrong coverage length")
    counts = Counter()
    counts["finite"] = int(np.count_nonzero(pixels == 0))
    counts["open"] = int(np.count_nonzero(pixels == 1))
    counts["other"] = int(np.count_nonzero(pixels == 2))
    counts["partial"] = int(np.count_nonzero((pixels > 2) & (pixels < 255)))
    if (pixels.size-counts["finite"], counts["open"], counts["partial"]) != expected:
        raise ValueError("Coverage does not match its transcript")
    return pixels, w, counts


def compare(root, before, after, group="test"):
    import numpy as np

    if not TAG.fullmatch(group) or before.casefold() == after.casefold():
        raise ValueError("Use a simple group name and distinct run tags")
    a = read_log(root, before)
    b = read_log(root, after)
    if a.keys() != b.keys():
        raise ValueError("Different pose lists")
    for key in sorted(a):
        p, width, old = mask(root, before, key, a[key][0])
        q, other_width, new = mask(root, after, key, b[key][0])
        if width != other_width or not np.array_equal(p == 0, q == 0):
            raise ValueError(f"Native depth coverage differs at {key}")
        if a[key][1] != b[key][1]:
            raise ValueError(f"Finite surface color differs at {key}")
        row = dict(group=group, pose=key[0], eye="LR"[key[1]], edge=width, finite=old["finite"],
                   changed=int(np.count_nonzero(p != q)),
                   lost_full=int(np.count_nonzero((p == 255) & (q != 255))), finite_hash_match="yes")
        for field in ("open", "partial", "other"):
            row[field+"_before"] = old[field]
            row[field+"_after"] = new[field]
        yield row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--group", default="test")
    args = parser.parse_args()
    rows = list(compare(args.folder, args.before, args.after, args.group))
    writer = csv.DictWriter(sys.stdout, fieldnames=FIELDS, lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return int(any(r["lost_full"] for r in rows))


if __name__ == "__main__":
    raise SystemExit(main())
