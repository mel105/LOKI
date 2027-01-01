#!/usr/bin/env python3
"""Writes gui/studio/plots/world.py, the outlines of countries for maps of the whole Earth.

Usage: make_world.py naturalearth_lowres.shp
The file is the map 1:110 million of Natural Earth (public domain, naturalearthdata.com).
"""

import os
import struct
import sys

OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "gui", "studio",
                      "plots", "world.py")
HEADER = '''"""
Outlines of countries for maps of the whole Earth.

Natural Earth, 1:110 million, public domain (naturalearthdata.com), rounded to 0.1 deg.
Written by tools/orbit/make_world.py. Each line is one outline: longitude, latitude, ... in
units of 0.1 deg.
"""

from __future__ import annotations

from typing import List

import numpy as np

_OUTLINES = """
'''
FOOTER = '''"""


def outlines() -> List[np.ndarray]:
    """Closed outlines, every one with the columns longitude and latitude [deg]."""
    return [np.array(line.split(), dtype=float).reshape(-1, 2) / 10
            for line in _OUTLINES.strip().splitlines()]
'''
POLYGON = 5


def main() -> None:
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    rings, at = [], 100
    while at < len(data):
        size = 2 * struct.unpack(">i", data[at + 4:at + 8])[0]
        body = data[at + 8:at + 8 + size]
        at += 8 + size
        if struct.unpack("<i", body[:4])[0] != POLYGON:
            continue
        parts, points = struct.unpack("<2i", body[36:44])
        first = list(struct.unpack(f"<{parts}i", body[44:44 + 4 * parts])) + [points]
        xy = struct.unpack(f"<{2 * points}d", body[44 + 4 * parts:44 + 4 * parts + 16 * points])
        for a, b in zip(first, first[1:]):
            ring = []
            for k in range(a, b):
                p = (round(10 * xy[2 * k]), round(10 * xy[2 * k + 1]))
                if not ring or ring[-1] != p:
                    ring.append(p)
            if len(ring) > 3:
                rings.append(ring)
    with open(OUTPUT, "w", encoding="ascii", newline="\n") as f:
        f.write(HEADER)
        for ring in rings:
            f.write(" ".join(f"{x} {y}" for x, y in ring) + "\n")
        f.write(FOOTER)
    print(f"{len(rings)} outlines")


if __name__ == "__main__":
    main()
