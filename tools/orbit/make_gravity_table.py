#!/usr/bin/env python3
"""Writes libs/loki_geodesy/src/egm2008Table.hpp from a gravity model in the ICGEM format.

Usage: make_gravity_table.py EGM2008.gfc
The model (tide free, fully normalised) is at https://icgem.gfz.de, its authors are
Pavlis, Holmes, Kenyon and Factor (2012), National Geospatial-Intelligence Agency.
"""

import os
import sys

DEGREE = 20
OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "libs",
                      "loki_geodesy", "src", "egm2008Table.hpp")
HEADER = """#pragma once

#include <array>

/**
 * @file egm2008Table.hpp
 * @brief Gravity field of the Earth EGM2008 to the degree {degree} (internal).
 *
 * Fully normalised coefficients, tide free; Pavlis, Holmes, Kenyon and Factor (2012).
 * Written by tools/orbit/make_gravity_table.py.
 */
namespace loki::geodesy {{

struct GravityTerm {{
    int    n, m;
    double c, s;
}};

inline constexpr double EGM2008_GM     = {gm!r};     ///< [m^3/s^2]
inline constexpr double EGM2008_RADIUS = {radius!r};         ///< [m]
inline constexpr int    EGM2008_DEGREE = {degree};

inline constexpr std::array<GravityTerm, {count}> EGM2008_TERMS{{{{
"""


def number(text: str) -> float:
    return float(text.lower().replace("d", "e"))


def main() -> None:
    head, terms = {}, []
    with open(sys.argv[1], encoding="ascii", errors="replace") as f:
        for line in f:
            cells = line.split()
            if len(cells) >= 5 and cells[0] == "gfc":
                n, m = int(cells[1]), int(cells[2])
                if 2 <= n <= DEGREE:
                    terms.append((n, m, number(cells[3]), number(cells[4])))
            elif len(cells) >= 2:
                head[cells[0]] = cells[1]
    terms.sort()
    if len(terms) != (DEGREE + 1) * (DEGREE + 2) // 2 - 3:
        sys.exit("The model does not have all terms.")
    with open(OUTPUT, "w", encoding="ascii", newline="\n") as f:
        f.write(HEADER.format(degree=DEGREE, count=len(terms), radius=number(head["radius"]),
                              gm=number(head["earth_gravity_constant"])))
        for n, m, c, s in terms:
            f.write(f"    {{{n}, {m}, {c!r}, {s!r}}},\n")
        f.write("}};\n\n} // namespace loki::geodesy\n")
    print(f"{len(terms)} terms")


if __name__ == "__main__":
    main()
