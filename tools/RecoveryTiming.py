"""Report only trials with the two controlled fake-display stalls present."""
from argparse import ArgumentParser
from pathlib import Path
from MotionTiming import read
from SceneTiming import measure


def compare(rows):
    projected = [r for r in rows if 0 <= r['s'] and r['projected']]
    if not projected or not {'wait', 'ease', 'requestedHz'}.issubset(projected[0]):
        raise ValueError("Need a display pacing trace")
    marks = []
    for due in (4.65, 6.65):
        hits = [r for r in projected if due <= r['s'] <= due + .3 and 85 <= r['wait'] < 250]
        if len(hits) != 1:
            raise ValueError("Missing or ambiguous fake display stall")
        marks.append(hits[0]['s'])
    if any(r['ease'] not in (0, 1, 2) for r in projected):
        raise ValueError("Unexpected pacing state")
    steps = [(b['s'], int(b['ease'])) for a, b in zip(projected, projected[1:]) if a['ease'] != b['ease']]
    if [s for _, s in steps] != [1, 2, 1, 0]:
        raise ValueError("Unfinished recovery or extra pressure")
    # The interval after the measured first recovery and before the control's
    # first step up is fixed for all trials, independent of actual pair rate.
    mid = measure(rows, 12.5, 17.8)
    post = [r for r in projected if 7.0 <= r['s'] < 30]
    gaps = sum(b['submit'] - a['submit'] > 1500 / a['requestedHz'] for a, b in zip(post, post[1:]))
    return dict(stall2=marks[1], recovered=steps[-1][0], seconds=steps[-1][0]-marks[1], gaps=gaps,
                **{k: mid[k] for k in ('game', 'pairs', 'scenes', 'age95', 'pairAge95')})


if __name__ == "__main__":
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("trials", type=Path, nargs="+")
    args = cli.parse_args()
    for n, p in enumerate(args.trials):
        v = compare(read(p))
        if not n:
            print("take", *v, sep="\t")
        print(p.stem, *(round(value, 2) for value in v.values()), sep="\t")
