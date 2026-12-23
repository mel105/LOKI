"""
Plots of loki_decomposition, drawn from decomposition_[dataset]_[parameter].csv:

    components   original series with the trend, seasonal component, residuals
    diagnostics  distribution and autocorrelation of the residuals
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name

COLUMNS = ("time_mjd", "original", "trend", "seasonal", "residual")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    col = series.read_columns(csv_path, COLUMNS, "loki_decomposition")
    name = series_name("decomposition", csv_path)
    date = style.mjd_to_date(col["time_mjd"])
    total = np.nanvar(col["original"])
    share = (", ".join(f"{part} {100 * np.nanvar(col[part]) / total:.0f} %"
                       for part in ("trend", "seasonal", "residual"))
             if total > 0 else "constant series")

    fig, axes = series.stack(f"Decomposition: {name}",
                             f"{series.span(date)}, {len(date):,} values. Variance relative to "
                             f"the original series: {share}", 3, 8.2, (1.5, 1, 1))
    a, b, c = axes
    series.raw_line(a, date, col["original"], "original")
    series.line(a, date, col["trend"], "trend")
    a.set_title("Original series and trend")
    a.set_ylabel("Value")
    style.legend_above(a, 2)
    for ax, part, title in ((b, "seasonal", "Seasonal component"), (c, "residual", "Residuals")):
        series.line(ax, date, col[part], part, style.BLUE, 0.9)
        series.zero_line(ax)
        ax.set_title(title)
        ax.set_ylabel("Value")
    # Same scale, so the size of the two parts can be compared.
    b.sharey(c)
    series.finish_time(axes, date)
    yield "components", fig

    if np.nanstd(col["residual"]) > series.SAME:
        yield "diagnostics", series.diagnostics(name, col["time_mjd"], col["residual"],
                                               "Residuals of the decomposition")
