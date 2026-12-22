"""
Static plots of LOKI results drawn with matplotlib from the output CSV files.

One module per LOKI program, listed in PLOTTERS. A plotter module defines

    figures(csv_path) -> iterator of (plot type, matplotlib Figure)

File names follow the LOKI convention [program]_[dataset]_[parameter]_[plottype].
matplotlib is optional: it is imported only when something is drawn, so LOKI
Studio starts without it. Everything runs in-process (no python subprocess),
because the packaged Studio has no python executable.
"""

from __future__ import annotations

import os
import threading
from typing import Dict, List

FORMATS = ("png", "pdf", "svg", "eps")
DEFAULT_FORMAT = "png"
REQUIREMENTS = "requirements-plots.txt"     # in gui/

# Program id -> module of this package.
PLOTTERS: Dict[str, str] = {"homogeneity": "homogeneity"}

# matplotlib settings are global, so only one thread draws at a time.
_LOCK = threading.Lock()


def supported(program: str) -> bool:
    return program in PLOTTERS


def missing_packages() -> str:
    """Empty when plots can be drawn, else the reason."""
    try:
        import matplotlib  # noqa: F401
        import numpy  # noqa: F401
    except ImportError as exc:
        return str(exc)
    return ""


def _plotter(program: str):
    # Plain imports, so that PyInstaller finds the modules.
    if program == "homogeneity":
        from . import homogeneity
        return homogeneity
    raise ValueError(f"No Python plots for program '{program}'.")


def render(program: str, csv_path: str, out_dir: str, fmt: str = DEFAULT_FORMAT) -> List[str]:
    """Draw all plots of one CSV file and return the paths of the images."""
    if fmt not in FORMATS:
        raise ValueError(f"Unknown plot format '{fmt}', use one of: {', '.join(FORMATS)}.")
    plotter = _plotter(program)
    from . import style

    stem = os.path.splitext(os.path.basename(csv_path))[0]
    os.makedirs(out_dir, exist_ok=True)
    paths = []
    with _LOCK, style.context():
        for plot_type, fig in plotter.figures(csv_path):
            path = os.path.join(out_dir, f"{stem}_{plot_type}.{fmt}").replace("\\", "/")
            fig.savefig(path, format=fmt)
            paths.append(path)
    return paths
