"""Compare animation histories on identical inputs and display deadlines.

These are CPU decisions. The second history does not write uniforms or
draw pixels. A different timestamp is not evidence of a visible change.
"""
from argparse import ArgumentParser
from collections import Counter
from pathlib import Path

from MotionTiming import read


def sample(r, twin):
    def field(name):
        if not twin:
            name = dict(Tested="JointTested", Accepted="JointAccepted",
                        Mixed="ClothMixed", Split="PlayerSplit").get(name, name)
        return r[("adTwin" if twin else "ad") + name]
    value = {name: field(name) for name in
             "Members Rendered Joined Sliding Stopped Halt Mixed Split Tested Accepted Pose Sample".split()}
    for name in ("Affine", "Failure"):
        value[name] = r.get(("adTwin" if twin else "ad") + name, 0)
    if (not 0 <= value["Joined"] <= value["Rendered"] <= value["Members"] or
            not 0 <= value["Affine"] <= value["Accepted"] <= value["Tested"] or
            not 0 <= value["Failure"] <= 511 or int(value["Failure"]) != value["Failure"] or
            (value["Failure"] and value["Accepted"] == value["Tested"]) or
            value["Pose"] <= 0 or value["Sample"] <= 0):
        raise ValueError("Invalid animation report")
    return value


def analyze(rows, start=10., end=26.):
    counts = Counter()
    previous = previous_key = mode = None
    for r in rows:
        if not start <= r["s"] < end:
            continue
        if not r["projected"] or not r["geometry"] or r["failed"] or r["adTick"] <= 0:
            raise ValueError("Expected a continuous True VR take with actors")
        key = (r["adTick"], r["adTime"], r["adTwinMode"], r["adPose"], r["adTwinPose"])
        if previous_key and previous_key[0] == key[0]:
            if key != previous_key:
                raise ValueError("Animation changed after publication")
            continue
        if previous_key and previous_key[0] > key[0]:
            raise ValueError("Unordered animation samples")
        previous_key = key
        counts["pairs"] += 1
        if r["adTime"] <= 0:
            counts["absent"] += 1
            previous = None
            continue
        if r["adTwinMode"] not in (1, 2, 3) or (mode and mode != r["adTwinMode"]):
            raise ValueError("Missing or changing twin policy")
        mode = int(r["adTwinMode"])
        if r["adTwinValid"] != 1:
            raise ValueError("The two solvers did not select identical inputs")
        a, b = sample(r, False), sample(r, True)
        if mode == 3:
            a, b = b, a
        if mode == 1 and a != b:
            raise ValueError("Identical policies diverged")
        if a["Tested"] or a["Accepted"]:
            raise ValueError("The reference used a proof")
        if any(a[name] != b[name] for name in ("Sample", "Members", "Rendered")):
            raise ValueError("Input clock or draw membership changed")
        counts["matched"] += 1
        counts["rescued"] += int(bool(b["Sliding"]) and not a["Sliding"])
        loss = bool(a["Sliding"]) and not b["Sliding"]
        counts["lost"] += int(loss)
        if loss and previous and previous[0]["Members"] != a["Members"]:
            counts["lostOnChange"] += 1
        if "adJointRestored" in r:
            restores = r["adJointRestored"]
            if (restores < 0 or int(restores) != restores or
                    ("lastRestored" in counts and restores < counts["lastRestored"])):
                raise ValueError("Invalid resident joint counter")
            if "lastRestored" in counts:
                counts["restored"] += int(restores - counts["lastRestored"])
            counts["lastRestored"] = int(restores)
        counts["tested"] += int(b["Tested"])
        counts["accepted"] += int(b["Accepted"])
        counts["affine"] += int(b["Affine"])
        if b["Failure"]:
            counts["failures"] += 1
            for bit, reason in enumerate("bounds nonfinite scale skew flip basis travel prior display".split()):
                counts[reason] += int(bool(int(b["Failure"]) & (1 << bit)))
        for side, this in enumerate((a, b)):
            name = ("standard", "proof")[side]
            if this["Pose"] > this["Sample"] + .002:
                raise ValueError("Animation predicted beyond its source")
            counts[name+"DelayUs"] += round(1000*(this["Sample"] - this["Pose"]))
            counts[name+"Off"] += int(not this["Sliding"])
            counts[name+"Mixed"] += int(bool(this["Mixed"]))
            counts[name+"Split"] += int(bool(this["Split"]))
            if previous:
                prev = previous[side]
                elapsed = r["predict"] - previous[2]
                if elapsed <= 0:
                    raise ValueError("Invalid display deadline")
                step = this["Pose"] - prev["Pose"]
                counts[name+"Still"] += int(abs(step) <= .002)
                counts[name+"Stops"] += int(bool(prev["Sliding"]) and not this["Sliding"])
                counts[name+"Back"] += int(step < -.002)
                counts[name+"Jump"] += int(abs(step - elapsed) > 20)
                counts[name+"StepUs"] += round(1000*abs(step - elapsed))
        counts["steps"] += int(previous is not None)
        previous = a, b, r["predict"]
    if not counts["steps"]:
        raise ValueError("No consecutive matched inputs")
    counts.pop("lastRestored", None)
    return mode, counts


def report(label, mode, values):
    print(label, mode, *(f"{k}={values[k]}" for k in
                         "pairs absent matched steps tested accepted rescued lost lostOnChange restored".split()))
    if values["affine"] or values["failures"]:
        print("  Check", *(f"{k}={values[k]}" for k in
                           "affine failures bounds nonfinite scale skew flip basis travel prior display".split()))
    for name in ("standard", "proof"):
        print(" ", name, *(f"{k}={values[name+k]}" for k in "Off Stops Still Back Jump Split Mixed".split()),
              f"meanDelayMs={values[name+'DelayUs']/values['matched']/1000:.3f}",
              f"meanAbsStepMs={values[name+'StepUs']/values['steps']/1000:.3f}")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--start", type=float, default=10.)
    parser.add_argument("--end", type=float, default=26.)
    args = parser.parse_args()
    total = Counter()
    for file in args.files:
        for path in sorted(file.glob("pace-*.tsv")) if file.is_dir() else [file]:
            mode, values = analyze(read(path), args.start, args.end)
            report(path.stem, ("", "control", "standard-drawn", "proof-drawn")[mode], values)
            if mode != 1:
                total.update(values)
    if total:
        report("All", "compared", total)
