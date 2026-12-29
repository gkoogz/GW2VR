"""Compare interleaved timings. Units are ns per call and ms per game post.
Do not infer overall throughput from an inner scope alone. Per-take counters
can persist across a restart, so difference only within the selected window.
"""
from argparse import ArgumentParser
from pathlib import Path
from MotionTiming import read


def summarize(rows, start=10, end=26, groups=("hs", "cf", "mc")):
    live = [r for r in rows if start <= r["s"] < end]
    if (len(live) < 2 or live[-1]["s"] - live[0]["s"] < end-start-.1 or
            any(r["failed"] or not r["geometry"] or not r["projected"] or r["stage"] for r in live)):
        raise ValueError("Incomplete stereo interval")

    def delta(k):
        if any(b[k] < a[k] for a, b in zip(live, live[1:])):
            raise ValueError("Counter reset in " + k)
        return live[-1][k] - live[0][k]

    posts = delta("pcPosts")
    if posts <= 0 or delta("pcDropped"):
        raise ValueError("Incomplete post counters")
    for group in groups:
        if group+"Checked" not in live[0]:
            continue
        count, wrong = delta(group+"Checked"), delta(group+"Wrong")
        if wrong:
            raise ValueError("Failed comparison in " + group)
        arms = {}
        for arm in ("Control", "Pilot"):
            n = delta(group+arm+"N")
            if n:
                arms[arm] = (n, delta(group+arm+"Ns")/n)
        if not count and not arms:
            continue
        if count and "Control" in arms:
            raise ValueError("Verification mixed with split")
        values = {"stage": group, "posts": posts, "checked": count}
        for k, (n, cost) in arms.items():
            values[k+"N"] = n
            values[k+"Ns"] = round(cost, 1)
        if len(arms) == 2:
            a, b = arms["Control"], arms["Pilot"]
            values["potentialMs"] = round((a[1] - b[1])*(a[0]+b[0])/posts/1e6, 4)
        yield values


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--start", type=float, default=10)
    parser.add_argument("--end", type=float, default=26)
    args = parser.parse_args()
    for path in args.paths:
        for file in sorted(path.glob("pace-*.tsv")) if path.is_dir() else [path]:
            try:
                for row in summarize(read(file), args.start, args.end):
                    print(file.stem, *(f"{k}={v}" for k, v in row.items()))
            except (OSError, KeyError, ValueError) as e:
                parser.error(f"{file.name}: {e}")
