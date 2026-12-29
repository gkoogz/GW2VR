"""Count opportunities for stereo actor updates during repeated displays.

Rates are events per second, never counts of visible characters. A candidate
requires changed interpolated CPU input bytes for a slot submitted in both
eyes. "outside" excludes updates confined to the fitted clip matrix. It counts
other uniforms or streamed XYZ, which can still be invisible or subpixel.
The ceilings assume every qualifying update was cheap enough to present on
time without delaying the next parent. The audit renders no extra pairs.
"""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read, report


fields = ("adTick adBound adGliding adPlayer1 adOther1 adPlayer2 adOther2 "
          "adNonClip1 adXYZ1 adNonClip2 adXYZ2").split()


def validate(row):
    values = tuple(row[k] for k in fields)
    if any(x < 0 or int(x) != x for x in values) or \
            not row["adGliding"] <= row["adBound"] <= 1024:
        raise ValueError("Invalid actor slot counts")
    if not row["adTick"] and row["adBound"]:
        raise ValueError("Actor counts on held pair")
    for k in ("1", "2"):
        changed = row["adPlayer" + k] + row["adOther" + k]
        if not max(row["adNonClip" + k], row["adXYZ" + k]) <= changed <= row["adGliding"]:
            raise ValueError("Inconsistent interpolation counts")
    return values


def analyze(rows, start=4, end=30):
    info = report(rows, start, end)
    if info[0] != "worker":
        raise ValueError("Expected a threaded True VR sample")
    window = [r for r in rows if start <= r["s"] < end]
    if not set(fields + ["predict"]).issubset(window[0]):
        raise ValueError("Expected actor delta timing")
    shown = [r for r in window if r["projected"]]
    seconds = (shown[-1]["submit"] - shown[0]["submit"]) / 1000
    period = 1000 / info[2]
    totals = dict.fromkeys(["game", "scenes", "pairs", "gliding", "possible"] +
                           [name + k for k in ("1", "2")
                            for name in ("repeat", "player", "other", "any", "outside", "xyz")], 0)
    previous = parent = None
    n = 0
    for r in window:
        if not r["projected"]:
            parent = None
            continue
        delta = validate(r)
        live = r["adTick"] and r["scene"] and r["pair"]
        if previous is not None:
            totals["game"] += r["source"] != previous["source"]
            totals["scenes"] += bool(live and r["scene"] != previous["scene"])
            if r["fresh"] and live:
                totals["pairs"] += 1
        if not live:
            parent = None
        elif r["fresh"]:
            # Count possible first updates only for parents whose next
            # display lies in the window, including a fresh first row.
            if r is not shown[-1]:
                totals["gliding"] += r["adGliding"] > 0
                totals["possible"] += r["adPlayer1"] + r["adOther1"] > 0
            parent = (r["scene"], r["pair"], delta)
            n = 0
        elif parent is not None:
            if parent != (r["scene"], r["pair"], delta):
                raise ValueError("Changed actor evidence on a repeated world pair")
            # Count only uninterrupted displays following an observed parent.
            # Missing the first repeat cannot turn the second into the first.
            if not 0.5 * period < r["predict"] - previous["predict"] < 1.5 * period:
                parent = None
            elif n < 2:
                n += 1
                k = str(n)
                player, other = r["adPlayer" + k], r["adOther" + k]
                xyz = r["adXYZ" + k]
                totals["repeat" + k] += 1
                totals["player" + k] += player > 0
                totals["other" + k] += other > 0
                totals["any" + k] += player + other > 0
                totals["outside" + k] += xyz + r["adNonClip" + k] > 0
                totals["xyz" + k] += xyz > 0
        previous = r
    # The target here is twice the observed scene rate in *pair* updates.
    # Frozen endpoints cannot increase the source or distinct scene rate.
    totals["need"] = max(0, 2 * totals["scenes"] - totals["pairs"])
    totals["ceiling1"] = totals["pairs"] + totals["any1"]
    totals["ceiling2"] = totals["ceiling1"] + totals["any2"]
    totals["outsideCeiling1"] = totals["pairs"] + totals["outside1"]
    totals["outsideCeiling2"] = totals["outsideCeiling1"] + totals["outside2"]
    return {k: v / seconds for k, v in totals.items()}


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    args = parser.parse_args()
    if not 0 <= args.start < args.end <= 30:
        parser.error("Select a window within the 30 second measurement")
    printed = False
    for root in args.paths:
        for path in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            try:
                result = analyze(read(path), args.start, args.end)
            except (OSError, ValueError) as exc:
                parser.error(f"{path.name} {exc}")
            if not printed:
                print("file", *(k + "/s" for k in result), sep="\t")
                printed = True
            print(path.name, *(round(v, 3) for v in result.values()), sep="\t")
    if not printed:
        parser.error("No pace files found")
