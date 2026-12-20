"""Compare lighting on adjacent pieces of the same native eye surface.

Inputs are a staged frame and optional replays of its opaque lighting pass.
The geometry and desktop depth choose the samples before reading candidate
colours. A discontinuity is a reason to inspect a region, not proof that its
lighting is wrong. A real shadow can also change the exposure.
"""
import argparse
import json
from pathlib import Path

import numpy as np

from CompareMotion import eye_point
from CompareWorld import flat, grid, image, project, row


def luminance(rgb):
    x = rgb.astype(np.float64) / 255.
    x = np.where(x <= .04045, x / 12.92, ((x + .055) / 1.055) ** 2.4)
    return x @ np.array([.2126, .7152, .0722])


def norm(v):
    return np.sqrt((v*v).sum(axis=1))


def dot(a, b):
    return (a*b).sum(axis=1)


def observations(x, y, eye, native, source):
    h, w = native.shape

    def point(dx, dy):
        d = native[y+dy, x+dx].astype(np.float64)
        valid = np.isfinite(d) & (d > 0) & (d <= 1)
        axial = .08 / np.where(valid, d, 1)
        return eye_point(x+dx, y+dy, axial, eye, w, h), valid

    p, valid = point(0, 0)
    u, ok = point(1, 0)
    v, good = point(0, 1)
    u -= p
    v -= p
    n = np.cross(u, v)
    mag = norm(n)
    n /= np.maximum(mag[:, None], 1e-12)
    uv, z, inside = project(p, eye, False)
    a, b = (uv * np.array(source.shape[::-1])).astype(int).T
    s = source[b.clip(0, source.shape[0]-1), a.clip(0, source.shape[1]-1)]
    seen = (s > 0) & (s < .998)
    valid &= ok & good & inside & seen & (mag > 1e-12)
    valid &= (norm(u) < .04*z) & (norm(v) < .04*z)
    incidence = np.abs(dot(n, p)) / np.maximum(1e-12, norm(p))
    ratio = eye[5]*s / np.maximum(z, 1e-5)
    return p, n, valid, incidence, ratio


def classify(a, b):
    p, n, valid, angle, ratio = a
    q, m, other, incidence, depth = b
    diff = p-q
    near = np.minimum(-p[:, 2], -q[:, 2])
    error = np.maximum(np.abs(dot(n, diff)), np.abs(dot(m, diff)))
    plane = valid & other & (dot(n, m) > .995) & (norm(diff) < .2*near)
    plane &= error < (.01 + .001*near)
    hidden = (ratio < .8) & (depth < .8)
    mismatch = ((ratio < .8) & (depth > 1.2)) | ((ratio > 1.2) & (depth < .8))
    direct = (np.abs(ratio-1) < .005) & (np.abs(depth-1) < .005)
    return {"grazing_hidden": plane & hidden & (np.maximum(angle, incidence) < .08),
            "order_change": plane & mismatch,
            "resolved_direct": plane & direct & (np.minimum(angle, incidence) > .25)}


def summary(delta):
    if not len(delta):
        return {"pairs": 0}
    return {"pairs": len(delta), "over_half_stop": int((delta > .5).sum()),
            "over_one_stop": int((delta > 1.).sum()),
            "median_stops": round(float(np.median(delta)), 4),
            "p95_stops": round(float(np.percentile(delta, 95)), 4)}


def study(folder, pose, replays=(), columns=320):
    if columns < 8 or columns > 1024:
        raise ValueError("Invalid sample count")
    prefix = f"{pose:02}-0-"
    eye = row(folder/"eyes.tsv", pose, 0)
    if (len(eye) < 21 or not 0 < eye[5] or not 0 < min(eye[6:8]) or
            not (eye[17] < eye[18] and eye[19] < eye[20]) or
            abs(np.linalg.norm(eye[10:14])-1) > .002):
        raise ValueError("Invalid saved eye")
    raw = image(folder/(prefix+"native.ppm"))
    native = flat(folder/(prefix+"native-depth.f32"), raw.shape)
    source = flat(folder/(prefix+"depth.f32"), (int(eye[4]), int(eye[3])))
    h, w = native.shape
    if min(h, w) < 16:
        raise ValueError("Image too small for a surface comparison")
    step = max(2, round(min(h, w)/80))
    y, x = grid(h-step, w-step, min(w-step, columns))
    a = observations(x, y, eye, native, source)
    variants = {"live": image(folder/(prefix+"recovered.ppm"))}
    for replay in replays:
        if replay.name in variants:
            raise ValueError("Duplicate replay")
        variants[replay.name] = image(replay/(prefix+"recheck-"+replay.name+".ppm"))
    if any(im.shape != raw.shape for im in variants.values()):
        raise ValueError("Mismatched lighting image")
    groups = {k: {} for k in variants}
    for dx, dy in [(0, step), (step, 0)]:
        b = observations(x+dx, y+dy, eye, native, source)
        masks = classify(a, b)
        def log_ratio(im):
            return np.log2((luminance(im[y, x])+.006) /
                           (luminance(im[y+dy, x+dx])+.006))
        texture = log_ratio(raw)
        for k, im in variants.items():
            delta = np.abs(log_ratio(im)-texture)
            for name, mask in masks.items():
                groups[k].setdefault(name, []).append(delta[mask])
    return {"pose": pose, "step_px": step, "tested_pairs": len(x)*2,
            "measurements": {k: {name: summary(np.concatenate(values))
                               for name, values in group.items()} for k, group in groups.items()}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("pose", type=int)
    parser.add_argument("replay", type=Path, nargs="*")
    parser.add_argument("--columns", type=int, default=320)
    args = parser.parse_args()
    print(json.dumps(study(args.folder, args.pose, args.replay, args.columns), indent=2))
