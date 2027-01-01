"""Bake the two original SVGs for ImGui. Run only when changing the art.

Requires fontTools, mapbox-earcut and numpy. The player and CMake consume
the checked-in geometry and need none of these packages or an SVG loader.
"""
import argparse
import math
from pathlib import Path
import re
from xml.etree import ElementTree as ET

import mapbox_earcut
import numpy as np
from fontTools.misc.transform import Transform
from fontTools.pens.basePen import BasePen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import parse_path

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "assets" / "brand"
OUTPUT = ROOT / "src" / "BrandMesh.inl"


class Contours(BasePen):
    def __init__(self):
        super().__init__(None)
        self.rings = []

    def _moveTo(self, p):
        self.rings.append([complex(*p)])

    def _lineTo(self, p):
        self.rings[-1].append(complex(*p))

    def _qCurveToOne(self, control, end):
        a, b, c = self.rings[-1][-1], complex(*control), complex(*end)
        count = max(2, math.ceil(math.sqrt(abs(a - 2*b + c))))
        for i in range(1, count + 1):
            t = i / count
            self.rings[-1].append((1-t)**2*a + 2*t*(1-t)*b + t*t*c)

    def _closePath(self):
        r = self.rings[-1]
        if r[-1] == r[0]:
            r.pop()
        # Screen coordinates. Inside is on the right, including at counters.
        area = sum((p.conjugate()*q).imag for p, q in zip(r, r[1:] + r[:1]))
        if (area > 0) != (len(self.rings) == 1):
            r.reverse()


def paths(node, matrix=Transform(), color=None):
    transform = node.get("transform", "")
    while transform:
        match = re.match(r"(translate|skewX)\(([^)]+)\)\s*", transform)
        if not match:
            raise ValueError(transform)
        args = [float(x) for x in match[2].split()]
        matrix = (matrix.translate(*args) if match[1] == "translate"
                  else matrix.skew(math.radians(args[0])))
        transform = transform[match.end():]
    color = node.get("fill", color)
    tag = node.tag.split("}")[-1]
    if tag == "path":
        pen = Contours()
        parse_path(node.attrib["d"], TransformPen(pen, matrix))
        yield color, pen.rings
    elif tag in ("svg", "g"):
        for child in node:
            yield from paths(child, matrix, color)
    elif tag != "title":
        raise ValueError(tag)


def bake(file, names):
    root = ET.parse(ART / file).getroot()
    layers = {}
    for color, rings in paths(root):
        layers.setdefault(color, []).append(rings)
    if len(layers) != len(names):
        raise ValueError("Unexpected layers in " + file)
    for name, (color, shapes) in zip(names, layers.items()):
        vertices, triangles = [], []
        for shape in shapes:
            base = len(vertices)
            points, ends = [], []
            for ring in shape:
                start = len(vertices)
                for i, p in enumerate(ring):
                    a, b = p - ring[i-1], ring[(i+1) % len(ring)] - p
                    # Precompute the offset to a one-pixel coverage fringe.
                    m = (a/abs(a) + b/abs(b)) * -.5j
                    m *= min(4, 1/abs(m)**2)
                    q = (round(p.real*16), round(p.imag*16))
                    points.append(q)
                    vertices.append((*q, round(m.real*512), round(m.imag*512),
                                     start + (i+1) % len(ring)))
                ends.append(len(points))
            tris = mapbox_earcut.triangulate_int32(np.array(points, dtype=np.int32),
                                                   np.array(ends, dtype=np.uint32))
            triangles.extend(int(x) + base for x in tris)
        if len(vertices) >= 65536 or any(abs(x) > 32767 for v in vertices for x in v):
            raise ValueError("Brand vertices out of range")
        rgb = tuple(bytes.fromhex(color[1:]))
        yield f"inline constexpr ImU32 {name}Color=IM_COL32({rgb[0]},{rgb[1]},{rgb[2]},255);"
        yield f"inline constexpr Vertex {name}Points[]={{"
        for i in range(0, len(vertices), 4):
            yield "    " + "".join("{%d,%d,%d,%d,%d}," % v for v in vertices[i:i+4])
        yield "};"
        yield f"inline constexpr unsigned short {name}Indices[]={{"
        for i in range(0, len(triangles), 24):
            yield "    " + "".join(f"{v}," for v in triangles[i:i+24])
        yield "};"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    lines = ["// Generated from assets/brand by tools/Brand.py. Edit the SVGs.",
             *bake("GW2VR.svg", ("game", "vr")),
             *bake("ProForever.svg", ("plate", "letters"))]
    data = ("\n".join(lines) + "\n").encode("ascii")
    if args.check:
        if not OUTPUT.is_file() or OUTPUT.read_bytes() != data:
            raise SystemExit("Rebuild the menu art with tools/Brand.py")
    else:
        OUTPUT.write_bytes(data)
