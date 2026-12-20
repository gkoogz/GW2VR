"""Summarize GW2VRSim WALK + EYE_PAIRS. Requires Python 3 and NumPy.

python tools/MeasureLiveWalk.py build/eyes path/to/report.txt walk.csv
Input depth files contain two row-major float32 planes in reversed-Z order.
Standard WALK compares current geometry with optional retained geometry.
FASTWALK compares the pre-shadow and post-shadow planes at the same pose.
Each plane can include retained draws if the shadow layer is unavailable.
Both precede color fill. Occupied depth alone cannot establish
correct placement or identify the material behind a foreground object.
"""
from argparse import ArgumentParser
from pathlib import Path
import csv
import math
import re
import numpy as np


def rows(report):
    text = report.read_text(encoding="utf-8-sig")
    done = set(map(int, re.findall(r"(?m)^Walk files (\d+) \| complete", text)))
    for match in re.finditer(r"(?m)^Walk sample (\d+) \| (.*)$", text):
        key = int(match[1])
        if key not in done:
            print(f"Skipping unconfirmed sample {key}")
            continue
        meta = {"key": key}
        for p in match[2].split(" | "):
            name, value = p.strip().rsplit(" ", 1)
            meta[name] = float(value)
            if name == "retained draws":
                break
        yield meta


def read_pair(folder, key):
    planes, colors = [], []
    for side in "LR":
        name = f"{key}-{side}"
        sig, dims, white, rgb = (folder/f"pose{name}.ppm").read_bytes().split(b"\n", 3)
        w, h = map(int, dims.split())
        if sig != b"P6" or white != b"255" or len(rgb) != w*h*3:
            raise ValueError(f"Bad eye image {name}")
        colors.append(np.frombuffer(rgb, np.uint8).reshape(h,w,3))
        z = np.fromfile(folder/f"depth{name}.bin", dtype="<f4").reshape(2,h,w)
        if not np.isfinite(z).all() or z.min() < 0 or z.max() > 1 or np.any(z[1] < z[0]):
            raise ValueError(f"Bad native depth pair {name}")
        planes.append(z)
    return np.stack(planes), colors


def stereo(combined, tan_x):
    # Parallel, aligned symmetric simulated lenses. A point at depth z m
    # moves horizontally by focal_length_px * 64 mm / z to the other eye.
    # Test both nearest horizontal texels, matching max(2 cm,2%) axial error.
    h,w = combined.shape[1:]
    shared = matched = 0
    for i in (0,1):
        src,dst = combined[i],combined[1-i]
        scale = (1 if i else -1)*.064*(.5*w/tan_x)/.08
        columns = np.arange(w,dtype=np.float32) + src*np.float32(scale)
        inside = (src>0) & (columns>=-.5) & (columns<w-.5)
        shared += int(inside.sum())
        base = np.floor(columns).astype(np.int32)
        match = np.zeros((h,w),bool)
        for j in (base, base+1):
            test = np.take_along_axis(dst, j.clip(0,w-1), axis=1)
            # Rearranged abs(.08/src-.08/test) <= max(.02,.02*.08/src)
            ok = np.abs(test-src) <= np.maximum(.25*src*test,.02*test)
            match |= inside & (test>0) & (j>=0) & (j<w) & ok
        matched += int(match.sum())
    return shared, matched


def pc(mask):
    return round(100.0*mask.mean(),3)


def measure(folder, meta, tan_x):
    planes, colors = read_pair(folder, meta["key"])
    a,b = planes[:,0],planes[:,1]
    h = a.shape[1]
    # A world pixel is a gain if newly populated or more than 2% closer.
    filled = (a==0) & (b>0)
    nearer = (a>0) & (a<.98*b)
    shared,matched = stereo(b, tan_x)
    diff = np.abs(colors[0].astype(np.int16)-colors[1])
    return {**meta, "pixels":a.size, "primary_pct":pc(a>0), "combined_pct":pc(b>0),
            "new_depth_pixels":int(filled.sum()), "closer_pixels":int(nearer.sum()),
            "primary_under50_pct":pc(a>.08/50), "combined_under50_pct":pc(b>.08/50),
            "lower_primary_under25_pct":pc(a[:,h//2:]>.08/25),
            "lower_combined_under25_pct":pc(b[:,h//2:]>.08/25),
            "lower_primary_under10_pct":pc(a[:,h//2:]>.08/10),
            "lower_combined_under10_pct":pc(b[:,h//2:]>.08/10),
            "stereo_shared":shared, "stereo_matched":matched,
            "stereo_match_pct":round(100*matched/shared,3) if shared else None,
            "rgb_delta_pct":pc(diff.max(axis=-1)>8)}


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    parser.add_argument("report",type=Path)
    parser.add_argument("csv",type=Path)
    parser.add_argument("--tan-x",type=float,default=math.tan(.7328151))
    args = parser.parse_args()
    data = [measure(args.folder,m,args.tan_x) for m in rows(args.report)]
    if not data:
        parser.error("No confirmed live walk snapshots in report")
    with args.csv.open("w",encoding="utf-8",newline="") as stream:
        out = csv.DictWriter(stream, fieldnames=list(data[0]))
        out.writeheader()
        out.writerows(data)
    print("pair   yaw   travel(m)   scene   age(ms)    native %   lower <25 m %    stereo %")
    for x in data:
        print(f"{x['key']:4} {x['yaw']:6.1f} {x['travel m']:10.2f} {x['sequence']:7.0f}"
              f" {x['primary age ms']:9.1f}   {x['primary_pct']:4.1f}/{x['combined_pct']:4.1f}"
              f"      {x['lower_primary_under25_pct']:4.1f}/{x['lower_combined_under25_pct']:4.1f}"
              f"       {x['stereo_match_pct']}")
    for label,start in (("first",100), ("second",120)):
        chosen = [x for x in data if start<=x["key"]<=start+12]
        missing = sorted(set(range(start,start+13))-{x["key"] for x in chosen})
        print(f"Turn {label} has {len(chosen)} pairs, {len(set(x['sequence'] for x in chosen))}"
              f" distinct packets, {sum(x['anchored']==1 for x in chosen)} anchored, missing {missing}")


if __name__ == "__main__":
    main()

