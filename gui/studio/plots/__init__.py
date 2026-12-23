"""
Static plots of LOKI results drawn with matplotlib from the output CSV files.

One module per LOKI program, its CSV files are described in PLOTTERS. A plotter module defines

    figures(csv_path) -> iterator of (plot type, matplotlib Figure)

and reuses style.py (look) and series.py (CSV reading, common figures).

File names follow the LOKI convention [program]_[dataset]_[parameter]_[plottype].
matplotlib is optional: it is imported only when something is drawn, so LOKI
Studio starts without it. Everything runs in-process (no python subprocess),
because the packaged Studio has no python executable.
"""

from __future__ import annotations

import os
import threading
from dataclasses import dataclass
from typing import Dict, List, Tuple

FORMATS = ("png", "pdf", "svg", "eps")
DEFAULT_FORMAT = "png"
REQUIREMENTS = "requirements-plots.txt"     # in gui/


@dataclass(frozen=True)
class CsvNames:
    """How a program names the CSV files its plots are drawn from."""

    prefix: str = ""
    suffixes: Tuple[str, ...] = ("",)

    def match(self, name: str) -> bool:
        stem, ext = os.path.splitext(name)
        return (ext.lower() == ".csv" and stem.startswith(self.prefix)
                and stem.endswith(self.suffixes))

    def series_name(self, stem: str) -> str:
        """[dataset]_[parameter] part of a file name without extension."""
        suffix = next((x for x in self.suffixes if x and stem.endswith(x)), "")
        stem = stem[:len(stem) - len(suffix)]
        return stem[len(self.prefix):] if stem.startswith(self.prefix) else stem


# Programs with Python plots.
PLOTTERS: Dict[str, CsvNames] = {
    "homogeneity": CsvNames(prefix="homogeneity_"),
    "outlier": CsvNames(suffixes=("_outlier", "_hat_matrix")),
}

# Programs whose gnuplot plots were replaced by the Python ones, with all their plot
# flags. A flag missing in the config counts as switched on, so every one is listed.
GNUPLOT_REPLACED: Dict[str, Tuple[str, ...]] = {
    "homogeneity": (
        "time_series", "comparison", "histogram", "acf", "pacf_plot", "qq_plot", "boxplot",
        "original_series", "adjusted_series", "homog_comparison", "deseasonalized",
        "seasonal_overlay", "residuals_with_bounds", "outlier_overlay", "leverage_plot",
        "change_points", "shift_magnitudes", "correction_curve"),
}

# matplotlib settings are global, so only one thread draws at a time.
_LOCK = threading.Lock()


def is_input(program: str, name: str) -> bool:
    """True if the program's plots are drawn from the CSV file with this name."""
    return program in PLOTTERS and PLOTTERS[program].match(name)


def without_gnuplot(program: str, config: dict) -> dict:
    """Copy of the config with the gnuplot plots off, or the config itself.

    The config is returned unchanged when the program still needs gnuplot or when
    the Python plots cannot be drawn: the user must not end up without any plot.
    """
    if program not in GNUPLOT_REPLACED or missing_packages():
        return config
    section = config.get("plots")
    section = section if isinstance(section, dict) else {}
    enabled = section.get("enabled")
    flags = dict.fromkeys([*(enabled if isinstance(enabled, dict) else ()),
                           *GNUPLOT_REPLACED[program]], False)
    return {**config, "plots": {**section, "enabled": flags}}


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
    if program == "outlier":
        from . import outlier
        return outlier
    raise ValueError(f"No Python plots for program '{program}'.")


def render(program: str, csv_path: str, out_dir: str, fmt: str = DEFAULT_FORMAT) -> List[str]:
    """Draw all plots of one CSV file and return the paths of the images."""
    if fmt not in FORMATS:
        raise ValueError(f"Unknown plot format '{fmt}', use one of: {', '.join(FORMATS)}.")
    plotter = _plotter(program)
    from . import style

    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = PLOTTERS[program].series_name(stem)
    os.makedirs(out_dir, exist_ok=True)
    paths = []
    with _LOCK, style.context():
        for plot_type, fig in plotter.figures(csv_path):
            path = os.path.join(out_dir, f"{program}_{name}_{plot_type}.{fmt}").replace("\\", "/")
            fig.savefig(path, format=fmt)
            paths.append(path)
    return paths
