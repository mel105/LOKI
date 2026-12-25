"""
Plots of loki_stationarity, drawn from [dataset]_[parameter]_stationarity.csv:

    overview     original series, tested (deseasonalized) series, first difference
    correlogram  ACF and PACF of the tested series and of its first difference
    diagnostics  distribution and autocorrelation of the tested series
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name

COLUMNS = ("mjd", "original", "residual", "diff1")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    col = series.read_columns(csv_path, COLUMNS, "loki_stationarity")
    name = series_name("stationarity", csv_path)
    date = style.mjd_to_date(col["mjd"])
    window, label = series.smoothing(float(col["mjd"][-1] - col["mjd"][0]))

    fig, axes = series.stack(f"Stationarity: {name}",
                             f"{series.span(date)}, {len(date):,} values. A stationary series "
                             "keeps its mean and spread all the time", 3, 8.2)
    for ax, key, title in zip(axes, ("original", "residual", "diff1"),
                              ("Original series", "Tested series", "First difference")):
        series.raw_line(ax, date, col[key], "values")
        ax.plot(date, style.running_mean(col["mjd"], col[key], window), color=style.BLUE_DARK,
                lw=2, label=label)
        ax.set_title(title)
        ax.set_ylabel("Value")
        style.legend_above(ax, 2)
    series.finish_time(axes, date)
    yield "overview", fig

    if np.nanstd(col["residual"]) > series.SAME and np.nanstd(col["diff1"]) > series.SAME:
        yield "correlogram", series.correlogram(
            f"Correlogram: {name}", "Grey band: values not different from zero (95 %)",
            (("tested series", col["residual"]), ("first difference", col["diff1"])))
        yield "diagnostics", series.diagnostics(name, col["mjd"], col["residual"],
                                               "Tested series")
