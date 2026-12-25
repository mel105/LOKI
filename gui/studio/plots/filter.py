"""
Plots of loki_filter, drawn from filter_[dataset]_[parameter].csv:

    overview     original and filtered series, residuals
    diagnostics  distribution and autocorrelation of the residuals
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name

COLUMNS = ("time_mjd", "original", "filtered", "residual")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    col = series.read_columns(csv_path, COLUMNS, "loki_filter")
    name = series_name("filter", csv_path)
    date = style.mjd_to_date(col["time_mjd"])
    residual = col["residual"]

    fig, (a, b) = series.stack(
        f"Filter: {name}", f"{series.span(date)}, {len(date):,} values, standard deviation of "
        f"the residuals {np.nanstd(residual):.3g}", 2, 6.2, (1.7, 1))
    series.raw_line(a, date, col["original"], "original")
    series.line(a, date, col["filtered"], "filtered", lw=1.3)
    a.set_title("Original and filtered series")
    a.set_ylabel("Value")
    style.legend_above(a, 2)
    series.line(b, date, residual, "residual", style.BLUE, 0.9)
    series.zero_line(b)
    b.set_title("Residuals (original minus filtered)")
    b.set_ylabel("Residual")
    series.finish_time((a, b), date)
    yield "overview", fig

    if np.nanstd(residual) > series.SAME:
        yield "diagnostics", series.diagnostics(name, col["time_mjd"], residual,
                                               "Original minus filtered")
