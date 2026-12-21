"""Measure stereo particle refresh separately from full-scene capture.

Use the actual draw submissions. A packet may refresh several materials,
and an unchanged packet can be reused for several stereo pairs. Neither
means a new effect happened. This report does not infer visible pixels.
"""

import argparse
import json
from pathlib import Path

from MeasureAnimation import age, fraction, rate, rows, sequence


def report(path, skip=5):
    trace = rows(path / "particle-pair.tsv", (9,))
    # When the parallel eye record is available, catch missing *pairs*
    # as well as truncated single eyes or conflicting counts.
    other = path / "animation-eyes.tsv"
    reference = rows(other, range(10, 1035)) if other.exists() else None
    samples = []
    checked = 0
    previous_tick = previous_scene = 0
    for left in trace:
        right = next(trace, None)
        checked += 1
        if (right is None or left[2] != 0 or right[2] != 1 or left[:2] != right[:2]
                or left[3:] != right[3:]):
            raise ValueError(f"Unpaired or inconsistent particle eyes at pair {checked}")
        tick, scene, _, base, packet, stamp, calls, updates, elements = left
        if reference is not None:
            for eye in (0, 1):
                ref = next(reference, ())
                if ref[:4] != (tick, base, scene, eye):
                    raise ValueError(f"Particle and animation traces diverge at pair {checked}")
        if tick < previous_tick or scene < previous_scene or tick < base:
            raise ValueError("Expected one continuous stereo run")
        previous_tick, previous_scene = tick, scene
        if (updates > calls or (updates and not (packet and elements and base <= stamp <= tick))
                or (not updates and (packet or elements or stamp))):
            raise ValueError(f"Inconsistent particle counters at pair {checked}")
        if scene > skip:
            samples.append(left)
    if reference is not None and next(reference, None) is not None:
        raise ValueError("Particle trace ended before the animation trace")
    if len(samples) < 2 or samples[0][0] == samples[-1][0]:
        raise ValueError("Need at least two timed pairs")
    span = samples[-1][0] - samples[0][0]
    active = [s for s in samples if s[7]]
    calls = sum(s[6] for s in samples)
    updates = sum(s[7] for s in samples)
    return dict(pairs_checked=checked, pairs=len(samples), duration_ms=span,
                pairs_hz=rate(len(samples)-1, span),
                full_scenes=sequence([s[1] for s in samples], span),
                effect_packets=sequence([s[4] for s in active], span),
                pairs_using_updates=len(active), eligible_draws=calls, refreshed_draws=updates,
                refreshed_fraction=fraction(updates, calls),
                refreshed_elements=sum(s[8] for s in active),
                packet_age_ms=age([s[0]-s[5] for s in active]),
                advance_over_scene_ms=age([s[5]-s[3] for s in active]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eyes", type=Path)
    parser.add_argument("--skip", type=int, default=5, help="Ignore scenes through this number for timing")
    args = parser.parse_args()
    print(json.dumps(report(args.eyes, args.skip), indent=2))
