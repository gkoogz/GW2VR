"""Check the local FrameHost panel-vr.tsv without reading any pictures.

Use on a controlled run with the golden beam enabled and GW2 in focus.
Times refer to the compositor's view of the current color packet. A stage
can submit a projection while still displaying a flat game image. Check the
stored painting as well as the OpenXR layer type.
"""
import argparse
import csv
import json
from pathlib import Path


def audit(rows):
    result = dict(frames=0, submitted=0, wrong_layer=0, blank_after_start=0,
                  visible_hands=0, missing_hands=0, lost_position=0, stale_packet=0,
                  map_reversals=0,
                  character=0, stereo_portrait=0, layered_or_missing=0, loading=0, map=0, arrivals=[])
    state = None
    previous = -1
    # Compare only the final, uninterrupted departure from a verified map.
    # Zooming, panning and quickly reopening it produce new tile pictures.
    departing = False
    low = 1.
    for row in rows:
        ms, packet, layers, panel, stored, paint, kind = (
            int(row[k]) for k in "ms packet layers panel stored paint kind".split())
        staged, live, geometry = (int(row[k]) for k in "staged projected geometry".split())
        opacity = float(row["opacity"])
        if not 0 <= opacity <= 1 or layers not in (0, 1, 2, 5, 6) or stored not in (0, 1, 2, 5, 6):
            raise ValueError("Invalid panel data")
        if ms < previous:
            raise ValueError("Non-monotonic headset clock")
        previous = ms
        result["frames"] += 1
        if not kind:
            result["blank_after_start"] += int(bool(result["submitted"]))
        else:
            result["submitted"] += 1
            result["wrong_layer"] += int(kind != 35)  # XR_TYPE_COMPOSITION_LAYER_PROJECTION
        # A lost pointer can invalidate the coordinates as well as the
        # beam. Count that as a failure instead of silently skipping it.
        if kind and opacity >= .5:
            result["visible_hands"] += 1
            result["missing_hands"] += int(not int(row["ray"]))
            result["lost_position"] += int(not all(0 <= float(row[k]) < 1 for k in ("x", "y")))
        # Character select may still have a visible panel when a model
        # pass is unavailable. A projection submission cannot prove depth.
        if panel == 3 or layers in (5, 6):
            paired = (kind == 35 and panel == 3 and staged and
                      layers == stored == 6 and paint == packet)
            result["stereo_portrait"] += int(paired)
            result["layered_or_missing"] += int(not paired)
        if layers:
            result[{1: "loading", 2: "map", 5: "character", 6: "character"}[layers]] += 1
            result["stale_packet"] += int(layers != stored or paint != packet)
        if geometry and layers == 2 and opacity >= .999:
            departing, low = True, opacity
        elif not geometry or layers or stored != 2:
            departing = False
        elif departing:
            low = min(low, opacity)
            if opacity > low + .01:
                result["map_reversals"] += 1
                departing = False
        if not geometry or layers in (5, 6):
            state = None
            continue
        if layers in (1, 2) and (not state or state["stack"] != layers):
            state = dict(stack=layers, started_ms=ms, first_world_ms=None,
                         covered=0, exposed=0, last_paint=0)
        if not state:
            continue
        if layers == state["stack"]:
            state["last_paint"] = packet
        if live:
            if state["first_world_ms"] is None:
                state["first_world_ms"] = ms
            state.update(stereo_ms=ms, wait_ms=ms-state["first_world_ms"])
            result["arrivals"].append(state)
            state = None
            continue
        if panel == 0:
            if state["first_world_ms"] is None:
                state["first_world_ms"] = ms
            # On a warm map return a retained 3D scene can be visible.
            # A missing picture is never sufficient to prove coverage on
            # a cold return, even if the new world is already rendering.
            covered = (staged and stored == state["stack"] and
                       paint == state["last_paint"] and
                       (state["stack"] == 2 or opacity >= .999))
            state["covered" if covered else "exposed"] += 1
    result["pending"] = state
    return result


def passes(data, loads, maps, require_stereo=False):
    trips = data["arrivals"]
    if require_stereo and (not data["stereo_portrait"] or data["layered_or_missing"]):
        return False
    return (data["submitted"] > 0 and data["visible_hands"] > 0 and
            not any(data[k] for k in ("wrong_layer", "blank_after_start",
                                      "missing_hands", "lost_position", "map_reversals",
                                      "stale_packet", "pending")) and
            sum(t["stack"] == 1 for t in trips) >= loads and
            sum(t["stack"] == 2 for t in trips) >= maps and
            all(not t["exposed"] for t in trips))


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("trace", type=Path)
    args.add_argument("--loads", type=int, default=1, help="minimum confirmed True VR loads")
    args.add_argument("--maps", type=int, default=0, help="minimum confirmed True VR map returns")
    args.add_argument("--require-stereo", action="store_true",
                      help="require a stereo model pair on every character-select frame")
    options = args.parse_args()
    if min(options.loads, options.maps) < 0:
        args.error("Minimum counts cannot be negative")
    with options.trace.open(encoding="ascii", newline="") as data:
        report = audit(csv.DictReader(data, delimiter=" "))
    print(json.dumps(report, indent=2))
    return 0 if passes(report, options.loads, options.maps, options.require_stereo) else 1


if __name__ == "__main__":
    raise SystemExit(main())
