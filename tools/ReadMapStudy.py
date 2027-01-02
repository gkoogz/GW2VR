"""Summarize a local GW2VRMapStudy trace without printing paths or any game image.

Counts describe conditions observed by the renderer, never human perception.
The two eyes are sampled independently. Do not equate source posts with XR pairs.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

TICK = re.compile(
    r"tick (\d+) map (\d+) atlas (\d+) received (\d+) stored (\d+) noLayers (\d+) "
    r"flat (\d+)/(\d+) raised (\d+)/(\d+) hud (\d+)/(\d+) accents (\d+),(\d+),(\d+),(\d+) "
    r"pairs (\d+) size (\d+)x(\d+)")
ROUTE = re.compile(r"routed (\d+)/(\d+) controls (\d+)/(\d+),(\d+)/(\d+),(\d+)/(\d+),(\d+)/(\d+)")
KINDS = ("any", "globe", "minimap", "tab", "item")


def summarize(path):
    if path.stat().st_size > 4_000_000:
        raise ValueError("Exceeded the bounded study size")
    raw = path.read_bytes()
    rows, pending, transfers = [], None, set()
    for line in raw.decode("ascii").splitlines():
        if line.startswith("tick "):
            m = TICK.fullmatch(line)
            if not m or pending:
                raise ValueError("Broken tick or missing route")
            pending = tuple(map(int, m.groups()))
        elif line.startswith("routed "):
            m = ROUTE.fullmatch(line)
            if not m or not pending:
                raise ValueError("Broken or unexpected route")
            row = pending + tuple(map(int, m.groups()))
            # HUD ready/submitted and accents reset on every presentation change.
            # Only the session counters can be differenced across a map boundary.
            if rows and (row[0] <= rows[-1][0] or any(
                    row[i] < rows[-1][i] for i in (*range(1, 10), 16, *range(19, 29)))):
                raise ValueError("Trace restarted")
            rows.append(row)
            pending = None
        elif line.startswith("transfer "):
            m = re.match(r"transfer \d+ (\d+)x(\d+) to (\d+)x(\d+) .* same 1$", line)
            if m:
                transfers.add(tuple(map(int, m.groups())))
        elif not line.startswith(("sample ", "draw ")):
            raise ValueError("Unrecognized record")
    if pending or len(rows) < 2:
        raise ValueError("Incomplete trace")

    length = eyes = best = best_eyes = 0
    for a, b in zip(rows, rows[1:]):
        d = [j-i for i, j in zip(a, b)]
        if (d[0] <= 800 and d[1] > 0 and d[1] == d[2] and d[3] == d[4] > 0
                and not any(d[5:8]) and min(d[8:10]) > 0):
            length += d[0]
            eyes += min(d[8:10])
            if length > best:
                best, best_eyes = length, eyes
        else:
            length = eyes = 0

    r = rows[-1]
    return dict(sha256=hashlib.sha256(raw).hexdigest(), ticks=len(rows),
                sourceMap=r[1], sourceAtlas=r[2], received=r[3], stored=r[4],
                noLayers=r[5], flat=r[6:8], raised=r[8:10], pairs=r[16],
                eyeSize=r[17:19], matchedTransfers=sorted(transfers),
                longestCompleteMs=best, completePerEyeMin=best_eyes,
                routes={name: r[19+2*k:21+2*k] for k, name in enumerate(KINDS)})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("counts", type=Path)
    print(json.dumps(summarize(parser.parse_args().counts), indent=2))
