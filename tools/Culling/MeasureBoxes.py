"""Compare the Lion's Arch tagged reference to the first shadow survey.

    python -B work/deep/metrics/MeasureBoxes.py work/upstream/run9/eyes
    python -B work/deep/metrics/MeasureBoxes.py --self-test

Use the straight, no-pan walk protocol in MeasureLightReach.py. A witness is
one distinct projected pixel per eye at the stopped view, transformed into
the level, rear-facing coordinates of source 1. Reconstruct it independently
from the stationary fit and the stopped fit. Only consider a witness excluded
when BOTH reconstructions are farther than the guard from EVERY candidate
box. A bounding box can rule out a placement but cannot identify a surface.
The complete survey covers only the logged calibrated index-count candidates.
"""

import argparse
import json
from pathlib import Path
import re

import numpy as np
import MeasureLightReach as light
import MeasureRegisteredRear as rear


def parse(lines):
    """Keep calibrated source-1 placements, including repeated instances."""
    boxes, attempts = [], {}
    start = None
    for i, line in enumerate(lines):
        if not line.startswith("Shadow box | source 1 | "):
            continue
        if start is None:
            start = i
        fields = line.split(" | ")
        if len(fields) != 7 or [x.split()[0] for x in fields[2:]] != [
                "tile", "indices", "stride", "min", "max"]:
            raise ValueError(f"Bad shadow box at line {i+1}")
        tile, n, stride = (int(x.split()[1]) for x in fields[2:5])
        lo, hi = [np.array(x.split()[1:], dtype=float) for x in fields[5:]]
        if (min(tile, n, stride) < 1 or lo.shape != (3,) or hi.shape != (3,)
                or not np.isfinite([lo, hi]).all() or (lo > hi).any()):
            raise ValueError(f"Invalid shadow box at line {i+1}")
        boxes.append((n, tile, stride, lo, hi))
    if not boxes:
        raise ValueError("No source-1 Shadow box records in this trace")
    # These summaries have no source field. Only use the one fit block that
    # contains the initial boxes. Later renewals can repeat in the trace.
    for line in lines[start:]:
        if line.startswith(("Shadow output |", "Shadow fit |", "Shadow renewal |")):
            break
        m = re.match(r"Shadow hint results \| indices (\d+) \| draws \d+ \| placements (\d+)", line)
        if m:
            attempts[int(m[1])] = int(m[2])
    return boxes, attempts


def survey(boxes, attempts):
    report = {}
    for n in sorted(set(attempts) | {b[0] for b in boxes}):
        hits = [b for b in boxes if b[0] == n]
        report[n] = dict(boxes=len(hits), attempts=attempts.get(n),
                         tiles=sorted({b[1] for b in hits}), strides=sorted({b[2] for b in hits}))
    return report


def distances(points, boxes, n):
    """Exact minimum Euclidean distance to the union, not its enclosing box."""
    same = np.full(len(points), np.inf)
    any_hint = same.copy()
    for count, _, _, lo, hi in boxes:
        squared = np.zeros(len(points))
        for axis in range(3):
            coord = points[:, axis]
            gap = np.maximum(0., np.maximum(lo[axis] - coord, coord - hi[axis]))
            squared += gap * gap
        np.minimum(any_hint, squared, out=any_hint)
        if count == n:
            np.minimum(same, squared, out=same)
    return np.sqrt(same), np.sqrt(any_hint)


def describe(direct, stop, missing, guard):
    if not np.isfinite(direct).any():
        return None
    nearest = np.minimum(direct, stop)
    outside = nearest > guard

    def spread(d):
        return np.percentile(d, [0, 50, 95]).round(3).tolist() if d.size else None

    return dict(inside_direct_pct=light.pct(direct == 0), inside_stop_pct=light.pct(stop == 0),
                outside_both=int(outside.sum()), outside_both_pct=light.pct(outside),
                missing_outside_both=int((outside & missing).sum()),
                missing_outside_both_pct=light.pct(outside[missing]),
                nearest_m_min_p50_p95=spread(nearest),
                missing_nearest_m_min_p50_p95=spread(nearest[missing]))


def witnesses(folder, lines, ref):
    first, _ = light.fit(folder, lines, 28, ref)
    stop, eyes = light.fit(folder, lines, 126, ref)
    if abs(first[2]["travel_m"]) > .1 or not first[2]["latest_caster_adoption"].startswith(
            "Caster layer | sequence 1 | adopted 1 "):
        raise ValueError("Cannot establish a stationary source-1 capture")
    groups = {}
    for eye in "LR":
        tag, points = ref[0][eye]
        src, dst, expected = rear.project(points, eye, *stop[:2])
        masks = rear.regions(src, tag)
        tags = tag.ravel()[src]
        match, _, farther, clear = rear.classify(eyes[eye][1], dst, expected)
        for name in ("gate control", "left roofs", "right roofs", "cliff"):
            for mid in np.unique(tags[masks[name]]):
                use = masks[name] & (tags == mid)
                p = points.reshape(-1, 3)[src[use]]
                groups.setdefault((name, int(mid)), []).append(np.column_stack((
                    light.at_start(p, eye, first), light.at_start(p, eye, stop),
                    (farther | clear)[use], match[use])))
    return first[2], stop[2], {k: np.concatenate(v) for k, v in groups.items()}


def analyze(groups, boxes, guard):
    report = {}
    for (region, mid), rows in groups.items():
        n = rear.FAMILIES[mid]
        a, b = rows[:, :3], rows[:, 3:6]
        missing = rows[:, 6].astype(bool)
        direct, any_direct = distances(a, boxes, n)
        stop, any_stop = distances(b, boxes, n)
        report[f"{region} #{mid}"] = dict(
            indices=n, samples=len(rows), missing=int(missing.sum()), matched=int(rows[:, 7].sum()),
            cross_check_m_p50_p95_max=np.percentile(np.linalg.norm(a-b, axis=1), [50, 95, 100]).round(3).tolist(),
            same_count=describe(direct, stop, missing, guard),
            all_hints=describe(any_direct, any_stop, missing, guard))
    return report


def totals(families):
    """Pool disjoint tag masks, weighting each projected pixel equally."""
    result = {}
    for label, r in families.items():
        region = label.split(" #")[0]
        g = result.setdefault(region, dict(samples=0, missing=0, matched=0,
                                          same_missing_tested=0, same_missing_outside=0,
                                          any_missing_outside=0))
        for key in ("samples", "missing", "matched"):
            g[key] += r[key]
        if r["same_count"] is not None:
            g["same_missing_tested"] += r["missing"]
            g["same_missing_outside"] += r["same_count"]["missing_outside_both"]
        g["any_missing_outside"] += r["all_hints"]["missing_outside_both"]
    return result


def measure(folder, root=rear.REFERENCE, key=79, guard=.5):
    lines = (folder.parent / "trace.txt").read_text().splitlines()
    boxes, attempts = parse(lines)
    first, stop, groups = witnesses(folder, lines, rear.reference(root, key))
    families = analyze(groups, boxes, guard)
    return dict(source=1, reference=key, first=first, stopped=stop, guard_m=guard,
                survey=survey(boxes, attempts), families=families, regions=totals(families))


def display(report):
    print(f"Source 1, reference {report['reference']}, guard {report['guard_m']} m, "
          f"right gate depth matches {report['first']['right_gate_pct']}% / {report['stopped']['right_gate_pct']}%")
    print("Surveyed boxes / attempted placements by index count")
    print("  ".join(f"{n}={v['boxes']}/{v['attempts'] if v['attempts'] is not None else '?'}"
                    for n, v in report["survey"].items()))
    if any(v["boxes"] != v["attempts"] for v in report["survey"].values()):
        print("Incomplete or unverified placement counts. Exclusions apply only to the logged boxes.")
    print("Witness            indices  pixels missing  match   same%    all%   miss same% miss all%   nearest m min/median (same, all)")
    def pct(group, key):
        val = group[key] if group else None
        return f"{val:7.2f}" if val is not None else "      -"
    def gap(group):
        if not group:
            return "-"
        d = group["missing_nearest_m_min_p50_p95"] or group["nearest_m_min_p50_p95"]
        return f"{d[0]:.2f}/{d[1]:.2f}"
    for label, r in report["families"].items():
        a, b = r["same_count"], r["all_hints"]
        print(f"{label:19} {r['indices']:6} {r['samples']:7} {r['missing']:7} {r['matched']:6} "
              f"{pct(a,'outside_both_pct')} {pct(b,'outside_both_pct')} "
              f"   {pct(a,'missing_outside_both_pct')}   {pct(b,'missing_outside_both_pct')}   "
              f"{gap(a):>11} {gap(b):>11}")
    cross = max(r["cross_check_m_p50_p95_max"][2] for r in report["families"].values())
    print(f"Maximum registration discrepancy {cross:.3f} m. Percentages are OUTSIDE the guard in both fits.")
    for region, r in report["regions"].items():
        if r["missing"]:
            print(f"{region} missing pixels outside same-count boxes "
                  f"{r['same_missing_outside']}/{r['same_missing_tested']}, "
                  f"outside all surveyed boxes {r['any_missing_outside']}/{r['missing']}")
    print("Missing means clear or farther at stop. Distances use missing pixels when present, else all.")
    print("A dash means no applicable boxes or samples. A box overlap cannot establish identity or visibility.")


def self_test():
    def line(source, n, lo, hi):
        return (f"Shadow box | source {source} | tile 2 | indices {n} | stride 36 "
                f"| min {lo} | max {hi}")
    boxes, attempts = parse([line(1, 1440, "0 0 0", "1 1 1"), line(1, 1440, "4 0 0", "5 1 1"),
                             line(1, 5184, "2 0 0", "3 1 1"),
                             "Shadow hint results | indices 1440 | draws 2 | placements 2 | added 1",
                             "Shadow output | light fits 1", line(11, 1440, "0 0 0", "5 5 5"),
                             "Shadow hint results | indices 1440 | draws 2 | placements 100 | added 2"])
    assert len(boxes) == 3 and survey(boxes, attempts)[1440]["attempts"] == 2
    p = np.array([[.5, .5, .5], [2.5, .5, .5], [5.4, 1.4, 1.], [5.6, .5, .5]])
    q = p.copy()
    q[3, 0] = 5.4  # One reconstruction within margin prevents exclusion.
    rows = np.column_stack((p, q, [0, 1, 1, 1], [1, 0, 0, 0]))
    r = analyze({("cliff", 429): rows, ("gate control", 233): rows}, boxes, .5)
    s = r["cliff #429"]
    assert s["same_count"]["outside_both"] == 2 and s["all_hints"]["outside_both"] == 1
    assert s["same_count"]["missing_outside_both_pct"] == 66.667
    assert r["gate control #233"]["same_count"] is None
    assert totals(r)["gate control"]["same_missing_tested"] == 0
    assert totals(r)["cliff"]["any_missing_outside"] == 1
    for bad in [[], [line(1, 1440, "0 0 0", "-1 1 1")], [line(1, 1440, "0 nan 0", "1 1 1")]]:
        try:
            parse(bad)
        except ValueError:
            continue
        raise AssertionError("Accepted malformed or missing placement data")
    print("Synthetic placement tests passed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path, nargs="?")
    parser.add_argument("--reference", type=Path, default=rear.REFERENCE)
    parser.add_argument("--reference-key", type=int, choices=(62, 79, 93), default=79)
    parser.add_argument("--guard", type=float, default=.5, help="distance margin in metres")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
    else:
        if not args.run or not 0 <= args.guard < 100:
            parser.error("Specify a run directory and a guard in [0,100) metres")
        folder = args.run if args.run.name == "eyes" else args.run / "eyes"
        result = measure(folder, args.reference, args.reference_key, args.guard)
        if args.json:
            print(json.dumps(result, indent=2, allow_nan=False))
        else:
            display(result)
