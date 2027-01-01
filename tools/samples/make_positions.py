"""
Makes samples/INPUT/positions.csv: positions of a navigation satellite with random errors.

The orbit is computed by loki_orbit. Take samples/config/orbit_numerical.json, satellite NAVIGATION,
time_zone UTC, forces.sunlight_m2_kg 0.022, 24 hours, step_minutes 15, and then:

    python tools/samples/make_positions.py OUTPUT/CSV/orbit_orbits_NAVIGATION_track.csv
"""

import csv
import datetime
import random
import sys
from pathlib import Path

SIGMA_M = 0.1           # of every axis
GROSS = {40: 3.0}       # row: error of z [m]
GPS_MINUS_UTC = datetime.timedelta(seconds=18)


def main(track: str) -> None:
    rng = random.Random(7)
    lines = ["# LOKI sample data -- computed positions of a satellite with random errors, one gross error",
             "# name;epoch GPS;x;y;z;standard deviation[m], ECEF"]
    with open(track, encoding="utf-8") as f:
        for i, row in enumerate(csv.DictReader(f, delimiter=";")):
            time = datetime.datetime.fromisoformat(row["utc"]) + GPS_MINUS_UTC
            xyz = [float(row[f"{axis}_ecef_m"]) + rng.gauss(0.0, SIGMA_M) for axis in "xyz"]
            xyz[2] += GROSS.get(i, 0.0)
            lines.append(f"NAVIGATION;{time:%Y-%m-%d %H:%M:%S};" + ";".join(f"{v:.3f}" for v in xyz) + f";{SIGMA_M}")
    out = Path(__file__).resolve().parents[2] / "samples" / "INPUT" / "positions.csv"
    out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{out}: {len(lines) - 2} positions")


if __name__ == "__main__":
    main(sys.argv[1])
