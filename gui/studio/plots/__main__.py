"""
Draw the plots of LOKI CSV files from the command line (run in gui/):

    python -m studio.plots homogeneity <file.csv> [more.csv] --out <dir> --format pdf
"""

from __future__ import annotations

import argparse
import os
import sys

from . import DEFAULT_FORMAT, FORMATS, PLOTTERS, missing_packages, render


def main() -> int:
    ap = argparse.ArgumentParser(prog="python -m studio.plots",
                                 description="Draw plots from LOKI CSV files.")
    ap.add_argument("program", choices=sorted(PLOTTERS))
    ap.add_argument("csv", nargs="+", help="CSV files written by the program")
    ap.add_argument("--out", default="", help="output directory (default: next to the CSV)")
    ap.add_argument("--format", default=DEFAULT_FORMAT, choices=FORMATS)
    args = ap.parse_args()

    problem = missing_packages()
    if problem:
        print(f"{problem}. Install: pip install -r gui/requirements-plots.txt", file=sys.stderr)
        return 1
    try:
        for path in args.csv:
            out = args.out or os.path.dirname(os.path.abspath(path))
            for image in render(args.program, path, out, args.format):
                print(image)
    except (OSError, ValueError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
