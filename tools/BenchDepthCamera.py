"""TD-05. Measure registration with the recorded Frame rig, without new captures.

This oracle is for the stationary Fixed glance only. The full stereo receipt
is checked first. No private paths, names, coordinates or pictures in output.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np

from BenchCenterProof import HEADER, MARKS
from BenchDepthSeam import analyze

# tests/FrameLens.h and tests/MotionPose.h, metres before world scaling.
IPD = .06403978
NECK = .086


def compare(left, right, yaw, scale, stereo):
    """Compare measured axes and positions to a fixed, pitched GW2 camera."""
    if (not .5 <= scale <= 2 or not 1 <= stereo <= 1.2 or not abs(yaw) < .63 or
            any(a.shape != (3, 4) or not np.isfinite(a).all() for a in (left, right))):
        raise ValueError("Invalid stationary Frame inputs")
    # A horizontal camera right stays horizontal regardless of pitch. The
    # simulator inputs only yaw, so binocular up gives the gravity direction
    # in this particular camera basis. No fit to either measured translation.
    up = (left[1, :3] + right[1, :3]) / 2
    pitch = math.atan2(float(up[2]), float(up[1]))
    horizontal = np.array([1., 0., 0.])
    gravity = np.array([0., math.cos(pitch), math.sin(pitch)])
    ahead = np.cross(horizontal, gravity)
    s, c = math.sin(yaw), math.cos(yaw)
    axes = np.stack([horizontal*c + ahead*s, gravity, ahead*c - horizontal*s])
    expected = NECK / scale * (horizontal*s - ahead*(1-c))
    baseline = axes[0] * (IPD * stereo / scale)
    mid = (left[:, 3] + right[:, 3]) * .5
    distance = lambda v: round(float(np.linalg.norm(v))*1000, 5)
    return dict(yawDegrees=round(math.degrees(yaw), 3),
                pitchDegrees=round(math.degrees(pitch), 3),
                midpointMm=distance(mid), errorMm=distance(mid-expected),
                leftMm=distance(left[:, 3] - (expected-baseline*.5)),
                rightMm=distance(right[:, 3] - (expected+baseline*.5)),
                spacingMm=distance(right[:, 3]-left[:, 3]),
                baselineErrorMm=distance(right[:, 3]-left[:, 3]-baseline),
                axisError=round(max(float(np.abs(a[:, :3] - axes).max()) for a in (left, right)), 8))


def yaw_map(lines):
    # MotionAuditRun::record publishes centerProof.seconds AFTER drawing.
    # A TDP header therefore names the preceding completed row. It is the
    # next row whose simulated pose actually reached these two targets.
    keys = next(lines).split()
    i, j, k, eyes = (keys.index(x) for x in ("s", "srHeadYaw", "srGlance", "tdEyes"))
    times = {}
    previous = -1.
    for line in lines:
        row = line.split()
        if len(row) != len(keys):
            raise ValueError("Incomplete pose table")
        t = float(row[i])
        if previous > 0:
            if not t > previous or previous in times:
                raise ValueError("Ambiguous pose timestamp")
            if row[k] == "1" and row[eyes] == "3":  # per-eye bitmask, L | R
                times[previous] = float(row[j])
        previous = t
    return times


def poses_from(raw, receipt):
    proof = receipt["visualOnly"]
    if proof.get("file") != "pace-01.tsv" or hashlib.sha256(raw).hexdigest() != proof.get("sha256"):
        raise ValueError("Pose receipt mismatch")
    return yaw_map(iter(raw.decode("utf-8-sig").splitlines()))


def measure(folder, scale, stereo, *, observer=None):
    receipt = json.loads((folder/"stereo-ownership.json").read_text(encoding="utf-8-sig"))
    run = json.loads((folder/"Run.json").read_text(encoding="utf-8-sig"))
    trial = run["trial"]
    if (receipt["revision"] != run["revision"] or receipt["map"] != trial["requestedMap"]
            or receipt["orbit"] != trial["orbit"] or receipt["glance"] != trial["glance"]):
        raise ValueError("Run and stereo receipt differ")
    if (not trial["glance"] or trial["orbit"] or len(trial["takes"]) != 1 or
            trial["takes"][0]["rig"] != "frame" or trial["variant"] != "tdcheck"):
        raise ValueError("Only the single stationary Fixed Frame glance has this oracle")
    poses = poses_from((folder/"pace-01.tsv").read_bytes(), receipt)
    seam = analyze(folder, observer=observer)
    pairs = []
    for m in range(len(MARKS)):
        samples = []
        for e in (0, 1):
            raw = (folder/f"center-01-{m:02}-{e}.tdp").read_bytes()
            if hashlib.sha256(raw).hexdigest() != receipt["ownership"][m*2 + e]["fileSha256"]:
                raise ValueError("Stereo evidence changed")
            header = HEADER.unpack_from(raw)
            if e == 0:
                t = header[4]
            elif header[4] != t:
                raise ValueError("Eye times differ")
            samples.append(np.array(header[5:17]).reshape(3, 4))
        stamp = round(t, 5)
        if stamp not in poses:
            raise ValueError("No following binocular pose for captured time")
        pairs.append(dict(mark=m, **compare(*samples, poses[stamp], scale, stereo)))
    peak = {key: max(row[key] for row in pairs) for key in
            ("errorMm", "leftMm", "rightMm", "baselineErrorMm", "axisError")}
    return dict(revision=seam["revision"], scale=scale, stereo=stereo, pairs=pairs,
                peak=peak, seam=seam["all"], eyes=seam["eyes"],
                aligned=all(v < (.0001 if k == "axisError" else 1.) for k, v in peak.items()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--scale", required=True, type=float, help="World size used during capture")
    parser.add_argument("--stereo", required=True, type=float, help="Stereo gain as a ratio, 1 for 100 percent")
    parser.add_argument("--require-aligned", action="store_true")
    args = parser.parse_args()
    result = measure(args.directory, args.scale, args.stereo)
    print(json.dumps(result, indent=2, allow_nan=False))
    if args.require_aligned and not result["aligned"]:
        raise SystemExit("Not registered")
