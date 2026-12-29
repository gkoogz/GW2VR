"""Check capture lanes and, optionally, the fixed Market Waypoint test framing.

Read-only, standard library, no game or headset. For a new scene, use --minimum
only when the projected ground effect is known to be continuously visible.
"""
import argparse
import collections
from pathlib import Path
import struct
import sys

COLUMNS = "pair seq draws runs read candidates staged submitted ready refused lane".split()
# Left, top, width, height, minimum score. Only meaningful in this recording
# setup. The values have no role in selecting draws, shaders or game content.
MARKET = {0: (77, 144, 16, 12, 600), 7: (87, 119, 18, 13, 1200), 23: (58, 119, 18, 13, 1200)}


def scenes(path):
    result = {}
    with path.open(encoding="ascii") as stream:
        if stream.readline().split() != COLUMNS:
            raise ValueError("unknown ground trace header")
        for line in stream:
            values = list(map(int, line.split()))
            if len(values) != len(COLUMNS) or min(values) < 0:
                raise ValueError("incomplete ground trace row")
            row = dict(zip(COLUMNS, values))
            if row["seq"] in result or row["lane"] not in (0, 1):
                raise ValueError("ambiguous scene or lane")
            result[row["seq"]] = row
    if not result:
        raise ValueError("empty trace")
    return result


def score(data, area):
    x, y, w, h, _ = area
    total = 0
    for row in range(y, y + h):
        start = (row * 192 + x) * 4
        for i in range(start, start + w * 4, 4):
            total += max(0, min(data[i+1], data[i+2]) - data[i] - 30)
    return total


def market(path, records, expected=200):
    frames = {}
    with path.open("rb") as stream:
        magic, w, h, dropped = struct.unpack("<IIII", stream.read(16))
        if (magic, w, h) != (0x31505647, 192, 192) or dropped:
            raise ValueError("expected a complete 192 x 192 pass trace")
        while True:
            header = stream.read(12)
            if not header:
                break
            pair, stage, sequence = struct.unpack("<III", header)
            data = stream.read(w * h * 4)
            if len(data) != w * h * 4:
                raise ValueError("truncated pass trace")
            if stage not in MARKET:
                continue
            if sequence not in records:
                raise ValueError("no matching scene for eye trace")
            key = pair, sequence
            result = frames.setdefault(key, {})
            if stage in result:
                raise ValueError("duplicate stage")
            result[stage] = score(data, MARKET[stage])
    pairs = sorted(pair for pair, _ in frames)
    if not pairs or len(pairs) != expected or any(p != pairs[0]+i for i,p in enumerate(pairs)):
        raise ValueError("incomplete or discontinuous stereo sequence")
    missing = collections.Counter()
    for (_, sequence), result in frames.items():
        if set(result) != MARKET.keys():
            raise ValueError("incomplete desktop and stereo sample")
        if result[0] < MARKET[0][-1]:
            raise ValueError("desktop baseline not visible, check scene and framing")
        left = result[7] >= MARKET[7][-1]
        right = result[23] >= MARKET[23][-1]
        if left != right:
            missing["one eye"] += 1
        if not left and not right:
            missing["both eyes"] += 1
        if bool(records[sequence]["draws"]) != (left and right):
            missing["count and image disagree"] += 1
    print(f"{len(pairs)} stereo pairs at Market Waypoint, absent in both eyes {missing['both eyes']}, "
          f"one eye {missing['one eye']}, count disagreed {missing['count and image disagree']}")
    return not sum(missing.values())


def check(folder, minimum=0, waypoint=False):
    rows = scenes(folder / "ground.tsv")
    ok = True
    used = 0
    for lane in (0, 1):
        subset = [row for row in rows.values() if row["lane"] == lane]
        if subset:
            used += 1
        missing = sum(row["draws"] < minimum for row in subset)
        empty = sum(row["draws"] == 0 for row in subset)
        bad = sum(row["read"] != row["runs"] or row["refused"] != 0 for row in subset)
        print(f"Lane {lane}   scenes {len(subset)}   empty {empty}   below minimum {missing}   read or refusal errors {bad}")
        ok = ok and not (missing or bad)
    if waypoint:
        if used != 2:
            raise ValueError("the overlap test needs both lanes")
        ok = market(folder / "passes.bin", rows) and ok
    return ok


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("directory", type=Path, help="the series/01 folder containing ground.tsv")
    cli.add_argument("--minimum", type=int, default=0, help="minimum expected draws on every adopted scene")
    cli.add_argument("--market", action="store_true", help="also require both lanes and check the recorded reference pixels")
    args = cli.parse_args()
    if args.minimum < 0:
        cli.error("the minimum must be nonnegative")
    try:
        return 0 if check(args.directory, args.minimum, args.market) else 1
    except (OSError, ValueError, struct.error) as error:
        print(f"Inconclusive. {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
