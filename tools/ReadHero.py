"""Read bounded, numeric Hero preview observations. No images or shader contents.
Use --frame N for the ordered target runs, --json for a downstream review.
Outputs binding candidates only. Never label a panel or claim a shader sampled a slot.
"""
from __future__ import annotations
import argparse
import json
import struct
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

HEADER = struct.Struct("<22I")
SURFACE = struct.Struct("<8I")
RUN = struct.Struct("<14I8i20I")
FRAMES, RUNS, SURFACES = 32, 8192, 1024
CAP = FRAMES * (HEADER.size + SURFACES * SURFACE.size + RUNS * RUN.size)
FLAGS = ("map", "order", "overflow", "slow", "incomplete", "context",
         "identity-changed", "extra-inputs", "interrupted")


def unpack(source, fmt):
    data = source.read(fmt.size)
    if len(data) != fmt.size:
        raise ValueError("Truncated numeric record")
    return fmt.unpack(data)


@dataclass(frozen=True)
class Surface:
    width: int
    height: int
    format: int
    samples: int
    bind: int
    mips: int
    layers: int

    def tag(self):
        return f"{self.width}x{self.height}/f{self.format}/{self.samples}x"


@dataclass(frozen=True)
class Run:
    phase: int
    family: int
    target: int
    depth: int
    color_format: int
    z_format: int
    sub: int
    zsub: int
    vs: int
    ps: int
    stride: int
    depth_state: int
    blend: int
    alpha: int
    vp: tuple
    clip: tuple
    sources: tuple
    first: int
    last: int
    total: int
    maximum: int

    @classmethod
    def decode(cls, row):
        inputs = tuple(row[j:j+4] for j in range(22, 38, 4) if row[j+1])
        return cls(*row[:14], row[14:18], row[18:22], inputs, *row[38:])

    @property
    def mesh(self):
        return self.depth and self.depth_state & 1 and self.maximum > 6

    def numbers(self):
        return dict(vars(self))


def frames(source):
    for expected in range(1, FRAMES+1):
        row = source.read(HEADER.size)
        if not row and expected > 1:
            return
        if len(row) != HEADER.size:
            raise ValueError("Absent or incomplete frame header")
        magic, schema, index, when, flags, moments, draws, ns, nr, ms, *keys = HEADER.unpack(row)
        if magic != 0x31485247 or schema != 1 or index != expected:
            raise ValueError("Not an ordered v1 Hero stream")
        if ns > SURFACES or nr > RUNS or draws > 32768 or flags >= (1 << len(FLAGS)):
            raise ValueError("Unknown flags or capacity exceeded")
        surfaces = {}
        for _ in range(ns):
            token, *description = unpack(source, SURFACE)
            if not token or token in surfaces or not all(description[:4]):
                raise ValueError("Bad surface table")
            surfaces[token] = Surface(*description)
        if any(token and token not in surfaces for token in keys) and not flags & 4:
            raise ValueError("Unknown target at phase marker")
        runs = []
        last = 0
        for _ in range(nr):
            r = Run.decode(unpack(source, RUN))
            tokens = (r.target, r.depth, *(link[1] for link in r.sources))
            if r.first != last+1 or not r.first <= r.last <= draws or r.phase > 5 or r.family > 3:
                raise ValueError("Noncontiguous draw range")
            if not flags & 4 and any(t and t not in surfaces for t in tokens):
                raise ValueError("Unknown input or output resource")
            if any(s[0] >= 16 for s in r.sources):
                raise ValueError("Bad input slot")
            last = r.last
            runs.append(r)
        if last != draws and not flags & 4:
            raise ValueError("Missing tail of draw sequence")
        if (moments & 56 != 56 or not keys[5] or not draws) and not flags & 16:
            raise ValueError("Undeclared incomplete frame")
        yield dict(index=index, time_ms=when, interval_ms=ms, flags=flags,
                   reasons=[name for bit,name in enumerate(FLAGS) if flags & (1 << bit)],
                   moments=moments, draws=draws, colors=keys[:6], depths=keys[6:],
                   surfaces=surfaces, runs=runs)
    if source.read(1):
        raise ValueError("Unexpected bytes after the sample limit")


def candidates(frame):
    """Traverse recorded bindings, not arbitrary similarly sized textures.
    An input is linked only to an earlier writer of the same known mip.
    Reassignment, clear, resolve and copy can still break such a path.
    """
    if frame["flags"] & ~128:
        return [], {}
    ui = frame["colors"][5]
    surfaces, runs = frame["surfaces"], frame["runs"]
    output = surfaces[ui]
    writers, spans, missing, hints = {}, {}, Counter(), []

    def link(r, path, through):
        if len(path) >= 4 or r.alpha >> 31:
            missing["truncated input set or deep path"] += 1
            return
        for slot, token, _, sub in r.sources:
            shape = surfaces[token]
            if sub == 0xffffffff or shape.layers != 1:
                missing["unknown subresource"] += 1
                continue
            if (token, sub) in through:
                missing["feedback"] += 1
                continue
            index = writers.get((token, sub))
            if index is None:
                missing["no observed writer"] += 1
                continue
            prev = runs[index]
            if prev.last >= r.first:
                missing["later overwrite"] += 1
                continue
            edge = (*path, (r.first, slot, token, prev.last))
            if prev.mesh:
                if prev.zsub == 0xffffffff or surfaces[prev.depth].layers != 1:
                    missing["unknown depth subresource"] += 1
                    continue
                yield prev, edge
            elif prev.maximum <= 6:
                yield from link(prev, edge, through | {(token, sub)})
            else:
                missing["intervening draw has no tested depth"] += 1

    for i, r in enumerate(runs):
        if r.phase == 5 and r.target == ui and r.sub != 0xffffffff:
            direct = r.mesh and ((0 < r.vp[2] < output.width or 0 < r.vp[3] < output.height)
                                 or (0 < r.clip[2]-r.clip[0] < output.width or
                                     0 < r.clip[3]-r.clip[1] < output.height))
            for model, path in ([(r, ())] if direct else link(r, (), {(ui, r.sub)})):
                if model.zsub == 0xffffffff or surfaces[model.depth].layers != 1:
                    missing["unknown depth subresource"] += 1
                    continue
                z = surfaces[model.depth]
                dkey = model.target, model.sub, model.depth
                hints.append(dict(path=path, model=model.first, last=model.last,
                                  mesh_draws=spans.get(dkey, 0) + (r.last-r.first+1 if direct else 0),
                                  target=surfaces[model.target].tag(), depth=z.tag(), depth_view=model.z_format,
                                  srv_capable=bool(z.bind & 8), model_vp=model.vp, model_stride=model.stride,
                                  writes_depth=bool(model.depth_state & 2), consumer=r.first,
                                  consumer_stride=r.stride, viewport=r.vp, clip=r.clip,
                                  blend=r.blend, alpha=r.alpha & 0x7fffffff))
        if r.target and r.sub != 0xffffffff:
            writers[r.target, r.sub] = i
            if r.mesh:
                key = r.target, r.sub, r.depth
                spans[key] = spans.get(key, 0) + r.last-r.first+1
        if len(hints) > 256:
            return [], {"too many plausible paths": len(hints)}
    # Report what is drawn both before and after each possible insertion
    # point. A quad alone is insufficient to recover an obscured backing.
    on_ui = [r for r in runs if r.target == ui and r.phase == 5]
    remaining = sum(r.last-r.first+1 for r in on_ui)
    before = 0
    offsets = {}
    for r in on_ui:
        remaining -= r.last-r.first+1
        offsets[r.first] = (before, remaining)
        before += r.last-r.first+1
    for hint in hints:
        hint["window_draws_before"],hint["window_draws_after"] = offsets[hint["consumer"]]
    return hints, dict(missing)

def describe(f):
    hints, gaps = candidates(f)
    return dict(sample=f["index"], ms=f["time_ms"], elapsed_ms=f["interval_ms"],
                draws=f["draws"], markers=f["moments"], warnings=f["reasons"],
                incomplete=bool(f["flags"] & ~128), runs=len(f["runs"]),
                binding_candidates=hints, unresolved=gaps)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("file",type=Path)
    p.add_argument("--json",action="store_true")
    p.add_argument("--frame",type=int,help="Show the numeric bindings from just this sample")
    args=p.parse_args()
    if not args.file.is_file() or args.file.stat().st_size > CAP:
        p.error("Expected a bounded trace")
    if args.frame is not None and not 1 <= args.frame <= FRAMES:
        p.error("Invalid sample")
    with args.file.open("rb") as source:
        found=False
        for f in frames(source):
            if args.frame is not None and f["index"]!=args.frame:
                continue
            found=True
            summary=describe(f)
            if args.frame is not None:
                summary.update(numeric_runs=[r.numbers() for r in f["runs"]],
                               surfaces={k: vars(v) for k,v in f["surfaces"].items()},
                               colors=f["colors"],depths=f["depths"])
            if args.json or args.frame is not None:
                print(json.dumps(summary,separators=(",",":")))
                continue
            hints=summary["binding_candidates"]
            print(f"#{f['index']:02d} +{f['time_ms']/1000:4.1f}s   {f['draws']:5d} draws  "
                  f"{f['interval_ms']:3d}ms   {len(hints)} binding candidates   {' '.join(f['reasons'])}")
            for item in hints[:8]:
                print(" ",item['target'],item["model_vp"],"depth",item["depth"],
                      "SRV flag",item["srv_capable"],"path",item["path"] or "direct",
                      "window before/after",item["window_draws_before"],item["window_draws_after"])
            if summary["unresolved"]:
                print("  unresolved",summary["unresolved"])
        if not found:
            p.error("Missing requested sample")
    if not args.json and args.frame is None:
        print("These are ordered bindings only. Clear, copy, resolve and shader usage are not observed.")


if __name__=="__main__":
    main()
