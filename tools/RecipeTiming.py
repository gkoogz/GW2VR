"""How much of a resident command recurs in the preceding same-lane packet?"""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read


fields = "Frames Resident Ready Capped Shape Bytes Known Versions Camera Exact Strict Us".split()
patches = "AllRows LinkedRows DirtyRows Patches DirtyWords".split()


def analyze(rows, start=4, end=30):
    selected = [r for r in rows if start <= r["s"] < end and r["projected"]]
    if len(selected) < 2 or not 0 <= start < end <= 30:
        raise ValueError("Select at least two projections in 30 seconds")
    prior = None
    stable = []
    for row in selected:
        all_fields = fields + (patches if "raAllRows" in selected[0] else [])
        current = {k: row["ra" + k] for k in all_fields}
        if prior is not None:
            if any(current[k] < prior[k] for k in all_fields):
                raise ValueError("Audit counters reset in selected interval")
            # The producer publishes multiple independent atomics. Bracket
            # the window with stable successive reads at both boundaries.
            if current == prior:
                stable.append(current)
        prior = current
    if len(stable) < 2:
        raise ValueError("No stable audit endpoints")
    n = {k: stable[-1][k] - stable[0][k] for k in all_fields}
    if not n["Frames"] or not n["Ready"]:
        raise ValueError("No admitted resident commands in this interval")
    if not (n["Resident"] >= n["Ready"] >= n["Shape"] >= n["Versions"] >=
            n["Camera"] >= n["Exact"] >= n["Strict"] >= 0
            and n["Shape"] >= n["Bytes"] >= n["Camera"]
            and n["Ready"] >= n["Known"] >= n["Versions"]):
        raise ValueError("Incoherent command sets")
    groups = dict(miss=n["Ready"] - n["Shape"], newMap=n["Shape"] - n["Versions"],
                  newLocal=n["Versions"] - n["Camera"], cameraOnly=n["Camera"] - n["Exact"],
                  exact=n["Exact"])
    result = dict(frames=n["Frames"], resident=n["Resident"], ready=n["Ready"],
                  capped=n["Capped"], auditMs=n["Us"] / (1000 * n["Frames"]))
    result.update({k + "Pct": 100 * v / n["Ready"] for k, v in groups.items()})
    # Independent diagnostics. Don't add to the five disjoint groups.
    for key in ("Shape", "Bytes", "Known", "Versions", "Camera", "Strict"):
        result[key.lower() + "Pct"] = 100 * n[key] / n["Ready"]
    if n.get("AllRows"):
        if not (n["AllRows"] >= n["LinkedRows"] >= n["DirtyRows"] >= n["Patches"] >= 0 and
                n["DirtyRows"] <= n["DirtyWords"] <= n["DirtyRows"] * 4):
            raise ValueError("Incoherent patch counts")
        # Optimistic. Each range uses a single four-byte descriptor.
        # Stream boundaries, patch tables and barriers may cost more.
        saved = 16 * (n["LinkedRows"] - n["DirtyRows"]) - 4 * n["Patches"]
        result["KBperFrame"] = 16 * n["AllRows"] / n["Frames"] / 1000
        result["linkedPct"] = 100 * n["LinkedRows"] / n["AllRows"]
        result["patchesPerFrame"] = n["Patches"] / n["Frames"]
        result["savedKB"] = saved / n["Frames"] / 1000
        result["savedPct"] = 100 * saved / (16 * n["AllRows"])
        if n["LinkedRows"]:
            result["changedPct"] = 100 * n["DirtyRows"] / n["LinkedRows"]
            result["wordPct"] = 25 * n["DirtyWords"] / n["LinkedRows"]
    return result


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    args = parser.parse_args()
    columns = None
    for path in args.paths:
        try:
            data = analyze(read(path), args.start, args.end)
        except (KeyError, OSError, ValueError) as exc:
            parser.error(f"{path.name}: {exc}")
        if not columns:
            columns = list(data)
            print("take", *columns, sep="\t")
        print(path.stem, *(round(data[k], 4) for k in columns), sep="\t")
