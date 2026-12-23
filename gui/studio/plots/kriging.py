"""
Plots of loki_kriging, one for each CSV file it writes.

[dataset]_[parameter]_kriging_predictions.csv:
    predictions  observed values and the prediction with its interval
[dataset]_[parameter]_kriging_variogram.csv:
    variogram    differences of the values by their distance in time
[dataset]_[parameter]_kriging_crossval.csv:
    crossval     errors on values left out of the prediction
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import field, series, style
from .names import series_name, table_kind
from .table import Table

Z95 = 1.96


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("kriging", csv_path)
    kind = table_kind("kriging", csv_path)
    if kind == "_kriging_variogram":
        yield "variogram", field.variogram(name, Table(
            csv_path, ("lag", "gamma", "pairs", "model_lag", "model_gamma"), "loki_kriging"),
            None)
    elif kind == "_kriging_crossval":
        yield "crossval", crossval(name, Table(csv_path, ("mjd", "error"), "loki_kriging"))
    else:
        yield "predictions", predictions(name, Table(
            csv_path, ("mjd", "value", "ci_lower", "ci_upper", "is_observed"), "loki_kriging"))


def predictions(name: str, t: Table) -> Figure:
    order = np.argsort(t["mjd"], kind="stable")
    mjd, value = t["mjd"][order], t["value"][order]
    lo, hi = t["ci_lower"][order], t["ci_upper"][order]
    seen = t["is_observed"][order] > 0
    date = style.mjd_to_date(mjd)
    fig = style.figure(f"Kriging: {name}",
                       f"{series.span(date)}, {int(seen.sum()):,} observed values, "
                       f"{int((~seen).sum()):,} predicted between or after them", 4.8)
    ax = fig.subplots()
    ax.fill_between(date, lo, hi, color=style.BAND, lw=0, label="confidence interval")
    ax.plot(date, value, color=style.BLUE_DARK, lw=1.2, label="kriging")
    ax.plot(date[seen], value[seen], ls="none", marker="o", ms=2.6, color=style.BLUE, mew=0,
            label="observed", rasterized=True)
    if (~seen).any():
        ax.plot(date[~seen], value[~seen], ls="none", marker="o", ms=3.2, color=style.ORANGE,
                mew=0, label="predicted")
    ax.set_xlim(date[0], date[-1])
    ax.set_ylabel("Value")
    style.legend_above(ax, 4)
    style.date_axis(ax)
    return fig


def crossval(name: str, t: Table) -> Figure:
    date, error = style.mjd_to_date(t["mjd"]), t["error"]
    what = field.error_summary(error)
    if "std_error" in t:
        s = t["std_error"]
        inside = 100 * np.mean(np.abs(s[np.isfinite(s)]) <= Z95)
        what += f", {inside:.0f} % within the expected 95 % range"
    fig = style.figure(f"Kriging cross-validation: {name}", what, 4.4)
    a, b = fig.subplots(1, 2, width_ratios=(1.7, 1))
    a.plot(date, error, ls="none", marker="o", ms=2.6, color=style.BLUE, mew=0, rasterized=True)
    series.zero_line(a)
    a.set_xlim(date[0], date[-1])
    a.set_title("Error in time")
    a.set_ylabel("Error on the left-out value")
    style.date_axis(a)
    field.error_histogram(b, error)
    return fig
