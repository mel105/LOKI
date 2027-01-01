#!/usr/bin/env python3
"""Writes libs/loki_geodesy/src/ut1Table.hpp (rotation of the Earth, motion of the pole) from the IERS series EOP 20 C04.

Usage: make_ut1_table.py eopc04.1962-now
The series is at https://hpiers.obspm.fr/iers/eop/eopc04/eopc04.1962-now
"""

import os
import sys

# First day [MJD] and TAI - UTC [s], as in Bulletin C of the IERS. Add a new leap second here.
LEAP_SECONDS = (
    (41317, 10), (41499, 11), (41683, 12), (42048, 13), (42413, 14), (42778, 15), (43144, 16),
    (43509, 17), (43874, 18), (44239, 19), (44786, 20), (45151, 21), (45516, 22), (46247, 23),
    (47161, 24), (47892, 25), (48257, 26), (48804, 27), (49169, 28), (49534, 29), (50083, 30),
    (50630, 31), (51179, 32), (53736, 33), (54832, 34), (56109, 35), (57204, 36), (57754, 37))
STEP = 30           # days
MJD, POLE_X, POLE_Y, UT1_UTC = 4, 5, 6, 7      # columns of the series
OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "libs",
                      "loki_geodesy", "src", "ut1Table.hpp")
HEADER = """#pragma once

#include <array>

/**
 * @file ut1Table.hpp
 * @brief Rotation of the Earth: UT1 minus TAI and the pole every {step} days (internal).
 *
 * From the series EOP 20 C04 of the IERS (Paris Observatory), written by
 * tools/sky/make_ut1_table.py. Linear interpolation is accurate to {error:.0f} ms,
 * i.e. {angle:.1f} arcsec of the rotation, and {pole:.2f} arcsec of the pole.
 */
namespace loki::geodesy {{

inline constexpr double UT1_TABLE_START = {start}.0;    ///< Modified Julian Date of the first value.
inline constexpr double UT1_TABLE_STEP  = {step}.0;       ///< Days.

/// UT1 - TAI in units of 0.1 ms.
inline constexpr std::array<int, {count}> UT1_MINUS_TAI{{
"""


def largest_error(series: dict, values: list, unit: float) -> float:
    """Of the linear interpolation between the values."""
    start, error = min(series), 0.0
    for day, value in series.items():
        i, rest = divmod(day - start, STEP)
        if i + 1 < len(values):
            middle = values[i] + (values[i + 1] - values[i]) * rest / STEP
            error = max(error, abs(middle * unit - value))
    return error


def write_values(f, values: list) -> None:
    for i in range(0, len(values), 10):
        f.write("    " + ", ".join(map(str, values[i:i + 10]))
                + (",\n" if i + 10 < len(values) else "\n"))
    f.write("};\n")


def main() -> None:
    series, pole = {}, ({}, {})
    with open(sys.argv[1], encoding="ascii", errors="replace") as f:
        for line in f:
            if line.startswith("#"):
                continue
            cells = line.split()
            day = int(float(cells[MJD]))
            if day >= LEAP_SECONDS[0][0]:
                leap = max(s for first, s in LEAP_SECONDS if first <= day)
                series[day] = float(cells[UT1_UTC]) - leap
                for p, column in zip(pole, (POLE_X, POLE_Y)):
                    p[day] = float(cells[column])
    start = LEAP_SECONDS[0][0]
    days = range(start, max(series) + 1, STEP)
    values = [round(1e4 * series[d]) for d in days]
    pole_x, pole_y = ([round(1e3 * p[d]) for d in days] for p in pole)
    error = largest_error(series, values, 1e-4)
    pole_error = max(largest_error(pole[0], pole_x, 1e-3), largest_error(pole[1], pole_y, 1e-3))
    with open(OUTPUT, "w", encoding="ascii", newline="\n") as f:
        f.write(HEADER.format(step=STEP, start=start, count=len(values), error=1000 * error,
                              angle=15 * error, pole=pole_error))
        write_values(f, values)
        for name, numbers in (("X", pole_x), ("Y", pole_y)):
            f.write(f"\n/// Coordinate {name.lower()} of the pole [0.001 arcsec].\n"
                    f"inline constexpr std::array<int, {len(numbers)}> POLE_{name}{{\n")
            write_values(f, numbers)
        f.write("\n} // namespace loki::geodesy\n")
    print(f"{len(values)} values, largest error {1000 * error:.1f} ms, {pole_error:.3f} arcsec")


if __name__ == "__main__":
    main()
