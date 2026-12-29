"""Group the motion recorder's cumulative elapsed times by processing stage."""
from argparse import ArgumentParser
from pathlib import Path

from MotionTiming import read
from SceneTiming import measure


capture = "stageUs mapGeoUs mapImageUs copyGeoUs copyImageUs unpackUs calibrateUs historyUs decodedUs"
builder = "packUs placementsUs surfaceUs instanceUs geometryUs indexUs groupUs"


def analyze(rows, start=4, end=30):
    sample = measure(rows, start, end)
    current = [r for r in rows if start <= r["s"] < end and r["projected"]]
    if len(current) < 2 or "scanCount" not in current[0]:
        raise ValueError("Expected a completed motion run with work counters")

    def diff(k):
        last = current[0][k]
        for r in current[1:]:
            if r[k] < last:
                raise ValueError(f"Counter reset inside the interval: {k}")
            last = r[k]
        return last - current[0][k]

    n, m, eyes = (diff(k) for k in ("scanCount", "makeCount", "eyePasses"))
    pairs = sum(r["fresh"] for r in current[1:])
    if min(n, m, eyes, pairs) <= 0:
        raise ValueError("No complete scene activity")
    sample.update(scan=n, make=m, eyePasses=eyes)
    for group, count in [(capture, n), (builder, m), ("issueUs", eyes)]:
        for field in group.split():
            sample[field[:-2] + "Ms"] = diff(field) / (1000 * count)
    sample["drawsPerPass"] = diff("eyeDraws") / eyes
    sample["issuePerPair"] = diff("issueUs") / (1000 * pairs)
    sample["uniformKiB"] = diff("uniformBytes") / (m * 1024)
    sample["uniformRanges"] = diff("uniformRanges") / m
    if "psOffered" in current[0]:
        sample["psOffered"] = diff("psOffered") / n
        sample["psSkipped"] = diff("psSkipped") / n
        sample["psRepeated"] = diff("psRepeated") / n
        sample["psKiB"] = diff("psSaved") / (n * 1024)
        sample["psPacked"] = diff("psPacked") / m
    return sample


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--start", type=float, default=4)
    parser.add_argument("--end", type=float, default=30)
    args = parser.parse_args()
    keys = ("game scenes pairs scan make decodedMs stageMs mapGeoMs mapImageMs copyGeoMs copyImageMs "
            "unpackMs calibrateMs historyMs packMs placementsMs surfaceMs instanceMs geometryMs indexMs groupMs "
            "uniformKiB uniformRanges psOffered psRepeated psKiB psSkipped psPacked eyePasses issueMs drawsPerPass "
            "issuePerPair").split()
    print("take", *keys, sep="\t")
    for root in args.paths:
        for path in sorted(root.glob("pace-*.tsv")) if root.is_dir() else [root]:
            result = analyze(read(path), args.start, args.end)
            print(path.stem, *(round(result[k], 3) if k in result else "-" for k in keys), sep="\t")
