"""Run a camera controller against recorded GW2 simulation clocks.

Each run needs matching drive.tsv, response.tsv and series/01/pairs.tsv.
A scene may be presented at several headset poses. Match the *captured*
camera back to the game tick. Estimate the change in camera angle for
a change to the original game commands, retaining the measured residual.
Keep independent clock, count and angle checks for every recording.

Output is a sensitivity analysis, never a claim of live gameplay. Scene
times, selection, game movement and response to a different request are
held fixed. The controller receives no future pose or display feedback.
"""
import argparse
import csv
import hashlib
import io
from pathlib import Path
import subprocess
import numpy as np


def wrap(angle):
    return (angle + np.pi) % (2 * np.pi) - np.pi


def separation(x, y):
    yaw = x[:, 0] - y[:, 0]
    a, b = x[:, 1], y[:, 1]
    return np.degrees(np.arccos(np.clip(np.sin(a)*np.sin(b) + np.cos(a)*np.cos(b)*np.cos(yaw), -1, 1)))


def rows(path, columns, skip=0):
    a = np.loadtxt(path, skiprows=skip, ndmin=2)
    if a.shape[1] != columns or len(a) < 40 or not np.all(np.isfinite(a)):
        raise ValueError(f"bad capture {path}")
    return a


def match_scene(d, p):
    # The receipt may be a whole game tick after camera sampling. Compare
    # angles as well as clocks. Never optimize a match against a candidate.
    unique, back = np.unique(p[:, 2], return_inverse=True)
    game = d[:, 4:6]
    matched = np.full(len(unique), -1, int)
    previous = -1
    for j, key in enumerate(unique):
        samples = p[p[:, 2] == key]
        original = samples[0, 6:8]
        if abs(wrap(samples[:, 6:8]-original)).max() > 1.e-4:
            raise ValueError("scene orientation changed without a new identity")
        capture = np.median(samples[:, 1]-samples[:, 18])
        dt = capture-d[:, 0]
        diff = np.degrees(np.linalg.norm(wrap(game-original), axis=1))
        possible = np.where((np.arange(len(d)) >= previous) & (dt >= -16) & (dt <= 80) & (diff < .02))[0]
        if not len(possible):
            continue
        # In a stationary stretch, position the sample one update before
        # the receipt. Do not let a rounded 4-decimal angle choose its time.
        previous = possible[np.argmin(abs(dt[possible]-np.median(np.diff(d[:, 0]))) + 300*diff[possible])]
        matched[j] = previous
    return matched[back.reshape(-1)]


def tick_response(ticks, seconds, reset, window=9):
    """Effective travel of a 50 ms game filter with a rolling frame duration.

    These are fitted response parameters, not GW2 constants. A repeated
    game tick consumes no movement. When the game advances several times,
    distribute the measured interval over the intervening ticks. Restart
    the history on an input gap. Use only the current and previous times.
    """
    if window < 1 or not np.isfinite(seconds).all() or not np.isfinite(ticks).all():
        raise ValueError("invalid game clock")
    rates = np.ones(len(ticks))
    history = []
    since = 0
    for i in range(len(ticks)):
        if reset[i]:
            history.clear()
            since = i
            continue
        steps = ticks[i] - ticks[since]
        if steps != int(steps) or not 0 <= steps <= 4 or seconds[i] < seconds[i-1]:
            raise ValueError("unsupported game tick gap")
        if not steps:
            rates[i] = 0.
            continue
        dt = (seconds[i] - seconds[since]) / steps
        if not .001 <= dt <= .125:
            raise ValueError("unsupported update duration")
        since = i
        remaining = 1.
        for _ in range(int(steps)):
            history.append(dt)
            if len(history) > window:
                history.pop(0)
            remaining *= max(0., 1. - 20. * sum(history) / len(history))
        rates[i] = 1. - remaining
    return rates


def inputs(folder, cadence=False):
    d = rows(folder/"drive.tsv", 16)
    r = rows(folder/"response.tsv", 18)
    p = rows(folder/"series/01/pairs.tsv", 22, 1)
    if not np.array_equal(d[:, :2], r[:, :2]) or (np.diff(d[:, 0]) < 0).any() or (d[:, 15] != 0).any():
        raise ValueError("game feedback is missing, out of order or reports a failed movement")
    if (np.diff(p[:, 0]) < 0).any() or (np.diff(p[:, 2]) < 0).any():
        raise ValueError("use a single uninterrupted display recording")
    # The test profile is a 30 fps game take with measured count sensitivity.
    # Check both axes against the original cumulative turn. A full capture
    # can include brief gaps where input released. Restart on each gap.
    restart = np.r_[True, (np.diff(d[:, 0]) > 125) | (np.diff(r[:, 3]) < 0)]
    age = d[:, 0] - np.maximum.accumulate(d[:, 0]*restart)
    gain = .2394*np.pi/180
    command = -gain*d[:, 6:8]
    travel = np.cumsum(command, axis=0)
    offsets = travel[np.maximum.accumulate(np.arange(len(d))*restart)] - command[np.maximum.accumulate(np.arange(len(d))*restart)]
    observed = np.unwrap(d[:, 4:6], axis=0)
    remaining = travel-offsets-(observed-observed[np.maximum.accumulate(np.arange(len(d))*restart)])
    good = ~restart[1:] & (age[1:] >= 250)
    if cadence:
        good &= np.diff(d[:, 1]) > 0
    upcoming = remaining[:-1][good]
    measured = np.diff(observed, axis=0)[good]
    usable = abs(upcoming) > np.radians(1.)
    if usable.sum() < 24:
        raise ValueError("insufficient independent camera changes")
    if cadence:
        alpha = tick_response(d[:, 1], r[:, 17], restart)
        if np.any(d[alpha == 0, 6:8]):
            raise ValueError("turn on a repeated tick")
        error = np.degrees(np.linalg.norm(measured - upcoming*alpha[1:][good, None], axis=1))
        if np.median(error) > .20 or np.quantile(error, .95) > 1.5:
            raise ValueError("unsupported rolling response")
    else:
        alpha = np.median(measured[usable]/upcoming[usable])
        error = np.degrees(np.linalg.norm(measured - upcoming*alpha, axis=1))
        if not .50 < alpha < .85 or np.quantile(error, .95) > .5:
            raise ValueError("unsupported response, use a separate model")
    match = match_scene(d, p)
    keep = (match >= 0) & (age[match] >= 500)
    if keep.sum() < .5*len(p):
        raise ValueError("too few matched frames")
    target = p[keep, 3:5].copy()
    target[:, 0] += p[keep, 5]
    return d, r, p, restart, gain, alpha, error, match, keep, target


def simulate(exe, d, r, restart, gain, alpha, p, ix):
    # At each game tick, expose only a preceding *completed* pair. Its
    # reported orientation changes with the counterfactual camera too.
    last = np.searchsorted(p[:, 1], d[:, 0], side='left') - 1
    source = ix[last]
    active = (last >= 0) & (source >= np.maximum.accumulate(np.arange(len(d))*restart)) & (source < np.arange(len(d)))
    packets = np.column_stack((p[last, 1]-p[last, 18], p[last, 6:8], source))
    packets[~active] = 0
    data = np.column_stack((restart, d[:, :2], r[:, 2:4], d[:, 2:4], r[:, 13:15], d[:, 4:6],
                            r[:, 10], r[:, 12], d[:, 14], r[:, 17], d[:, 6:8],
                            np.broadcast_to(np.minimum(alpha, 1.), (len(d),)), np.full(len(d), gain), packets))
    text = io.StringIO()
    np.savetxt(text, data, fmt="%.17g")
    result = subprocess.run([str(exe)], input=text.getvalue(), text=True, capture_output=True, timeout=20, check=True)
    v = np.loadtxt(io.StringIO(result.stdout), ndmin=2)
    if v.shape != (len(d), 5) or not np.isfinite(v).all():
        raise ValueError("invalid replay")
    return v


def metrics(data):
    return dict(n=len(data), p50=np.quantile(data, .5), p95=np.quantile(data, .95), peak=data.max(),
                over10=int((data > 10).sum()), over20=int((data > 20).sum()))


def study(paths, versions, out, cadence=False):
    grouped = {}
    records = []
    for path in paths:
        d, r, p, restart, gain, alpha, error, ix, keep, target = inputs(path, cadence)
        for label, exe in versions.items():
            variants = [("observed", alpha)] if exe is None else [("fit", alpha), ("slow", alpha*.95), ("fast", alpha*1.05)]
            for model, rate in variants:
                v = np.zeros((len(d), 5)) if exe is None else simulate(exe, d, r, restart, gain, rate, p, ix)
                turns = d[:, 6:8] if exe is None else v[:, 2:4]
                actual = p[keep, 6:8] + v[ix[keep], :2]
                angles = separation(actual, target)
                grouped.setdefault((label, model), []).append(angles)
                records.append(dict(recording=path.parent.name+"/"+path.name, build=label, model=model,
                                    total=len(p), resets=int(restart.sum()), gain=gain, response=np.median(np.minimum(rate, 1.)),
                                    residual_p95=np.quantile(error,.95), failures=int(v[:, 4].sum()),
                                    command_counts=int(abs(turns).sum()), **metrics(angles)))
    out.mkdir(exist_ok=False, parents=True)
    with (out/"cameras.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=records[0].keys())
        w.writeheader()
        w.writerows(records)
    with (out/"controller-sha256.tsv").open("w") as f:
        for label, exe in versions.items():
            if exe:
                print(label, hashlib.sha256(exe.read_bytes()).hexdigest(), file=f, sep="\t")
    for key, data in grouped.items():
        m = metrics(np.concatenate(data))
        subset = [t for t in records if (t["build"], t["model"]) == key]
        print(*key, " ".join(f"{k}={v:.3f}" for k,v in m.items()),
              "failures", sum(t["failures"] for t in subset), "counts", sum(t["command_counts"] for t in subset))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--controller", nargs=2, metavar=("NAME", "EXE"), required=True, action="append")
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("folder", nargs="+", type=Path)
    parser.add_argument("--cadence", action="store_true", help="validate and replay a variable tick response")
    opts = parser.parse_args()
    controllers = {"recorded": None}
    for name, path in opts.controller:
        if not name.isalnum() or name in controllers:
            parser.error("invalid or duplicate controller label")
        controllers[name] = Path(path).resolve(strict=True)
    files = [p.resolve(strict=True) for p in opts.folder]
    if len(set(files)) != len(files):
        parser.error("duplicate recording")
    study(files, controllers, opts.out, opts.cadence)
