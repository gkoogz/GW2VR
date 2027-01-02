"""Read one local addon-window counters file. Never print user content or paths."""
import argparse
import hashlib
import json
from pathlib import Path
import re

GATES = "frames indexed packed output blend raster matrix matched sampled sent same".split()
FIELDS = ("ms frames indexed packed output blend raster matrix matched sampled packets kib saved missing "
          "aborted overflow sent busy closed max_w max_h updated menus_l menus_r extra_l extra_r same "
          "pairs width height").split()
LINE = re.compile(
    r"windows (\d+) frames (\d+) indexed (\d+) packed (\d+) output (\d+) blend (\d+) "
    r"raster (\d+) matrix (\d+) matched (\d+) sampled (\d+) packets (\d+) KiB (\d+) "
    r"saved (\d+) missing (\d+) aborted (\d+) overflow (\d+) sent (\d+) busy (\d+) closed (\d+) "
    r"atlas (\d+)x(\d+) updated (\d+) eyes (\d+)/(\d+) extra (\d+)/(\d+) same (\d+) pairs (\d+) "
    r"size (\d+)x(\d+)")


def windows(raw, start=0, end=None):
    if len(raw) > 4_000_000 or not raw.endswith(b"\n"):
        raise ValueError("Unfinished or oversized file")
    rows = []
    for line in raw.decode("ascii").splitlines():
        m = LINE.fullmatch(line)
        if not m or len(rows) >= 600 or any(len(v) > 20 for v in m.groups()):
            raise ValueError("Unexpected window study record")
        row = dict(zip(FIELDS, map(int, m.groups())))
        if rows and (row["ms"]-rows[-1]["ms"] < 500 or
                     any(row[k] < rows[-1][k] for k in FIELDS[1:-2])):
            raise ValueError("Combined, out-of-order or reset counters")
        # Admission counts are game-thread snapshots. Eye counters are
        # independent atomics. Do not require left and right equality.
        if any(row[b] > row[a] for a, b in zip(GATES[1:9], GATES[2:10])) or row["updated"] < row["sent"]:
            raise ValueError("Invalid admission counters")
        rows.append(row)
    if not rows or start < 0 or (end is not None and end <= start):
        raise ValueError("Bad interval")
    first = rows[0]["ms"]
    chosen = [r for r in rows if start <= (r["ms"]-first)/1000 and
              (end is None or (r["ms"]-first)/1000 <= end)]
    if len(chosen) < 2:
        raise ValueError("Need two or more observations")
    a, b = chosen[0], chosen[-1]
    delta = {key: b[key]-a[key] for key in FIELDS[1:-2] if not key.startswith("max_")}
    reasons = [k for k in ("overflow", "aborted", "missing") if delta[k]]
    if not delta["pairs"]:
        reasons.append("no_stereo_submission")
    sizes = sorted({(r["width"], r["height"]) for r in chosen if r["width"] and r["height"]})
    if len(sizes) != 1:
        reasons.append("no_stable_eye_size")
    if not delta["same"] or not min(delta["extra_l"], delta["extra_r"]):
        reasons.append("no_matching_menu_pair")
    first_empty = next((k for k in GATES if not delta[k]), None)
    if first_empty:
        reasons.append("no_" + first_empty)
    # These are observation windows, not a count of distinct physical frames.
    best = current = 0
    for prev, cur in zip(chosen, chosen[1:]):
        elapsed = cur["ms"]-prev["ms"]
        if (elapsed <= 850 and all(cur[k] > prev[k] for k in ("frames", "sent", "same", "pairs"))
                and all(cur[k] == prev[k] for k in ("overflow", "missing", "aborted", "closed"))):
            current += elapsed
            best = max(best, current)
        else:
            current = 0
    return dict(sha256=hashlib.sha256(raw).hexdigest(), samples=len(chosen), start_ms=a["ms"]-first,
                end_ms=b["ms"]-first, eyes=sizes, delta=delta, first_empty_gate=first_empty,
                cautions=reasons, longest_consecutive_reporting_ms=best,
                limit="Counts cannot identify ArcDPS or Nexus, prove visual quality, or establish click delivery.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=float, default=0, help="Seconds from first record")
    parser.add_argument("--end", type=float, help="Seconds from first record")
    args = parser.parse_args()
    try:
        with args.log.open("rb") as stream:
            print(json.dumps(windows(stream.read(4_000_001), args.start, args.end), indent=2))
    except (ValueError, OSError):
        parser.exit(2, "Missing, invalid or incomplete window measurements.\n")
