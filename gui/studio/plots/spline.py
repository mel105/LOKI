"""
Plots of loki_spline, one group for each CSV file it writes.

[dataset]_[parameter]_spline_fit.csv:
    overview     observed series with the B-spline and its knots, residuals
    diagnostics  distribution and autocorrelation of the residuals
[dataset]_[parameter]_spline_cv.csv:
    crossval     error of the cross-validation by the number of control points
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table, sibling

COLUMNS = ("index", "mjd", "observed", "fitted", "residual", "ci_lower", "ci_upper")
MAX_KNOTS = 120                 # more knots would merge into a grey area


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("spline", csv_path)
    if table_kind("spline", csv_path) == "_spline_cv":
        t = Table(csv_path, ("n_ctrl", "cv_rmse", "n_ctrl_used"), "loki_spline")
        if "cv_rmse" in t:
            yield "crossval", crossval(name, t)
        return
    col = series.read_columns(csv_path, COLUMNS, "loki_spline")
    info = sibling(csv_path, "_spline_fit", "_spline_cv")
    yield "overview", overview(name, col, Table(info, (), "loki_spline") if info else None)
    if np.nanstd(col["residual"]) > series.SAME:
        yield "diagnostics", series.diagnostics(name, col["mjd"], col["residual"],
                                               "Observed minus fitted")


def overview(name: str, col: dict, info) -> Figure:
    date = style.mjd_to_date(col["mjd"])
    what = f"{len(date):,} values"
    if info is not None:
        what += (f", {info.scalar('n_ctrl_used'):.0f} control points, "
                 f"R\N{SUPERSCRIPT TWO} = {info.scalar('r_squared'):.3f}")
    fig, (a, b) = series.stack(f"B-spline: {name}", f"{series.span(date)}, {what}", 2, 6.2,
                               (1.7, 1))
    a.fill_between(date, col["ci_lower"], col["ci_upper"], color=style.BAND, lw=0,
                   label="confidence interval")
    a.plot(date, col["observed"], ls="none", marker="o", ms=2, color="#6aabf1", mew=0,
           label="observed", rasterized=len(date) > style.MAX_SERIES_POINTS)
    series.line(a, date, col["fitted"], "B-spline")
    entries = 3
    if info is not None and "knot_index" in info:
        knots = info["knot_index"]
        if len(knots) <= MAX_KNOTS:
            at = style.mjd_to_date(np.interp(knots, col["index"], col["mjd"]))
            a.plot(at, np.zeros(len(at)), ls="none", marker="|", ms=9, mew=1.2,
                   color=style.ORANGE, transform=a.get_xaxis_transform(), clip_on=False,
                   label="knots")
            entries = 4
    a.set_title("Observed series and B-spline")
    a.set_ylabel("Value")
    style.legend_above(a, entries)
    series.line(b, date, col["residual"], "residual", style.BLUE, 0.9)
    series.zero_line(b)
    b.set_title("Residuals (observed minus fitted)")
    b.set_ylabel("Residual")
    series.finish_time((a, b), date)
    return fig


def crossval(name: str, t: Table) -> Figure:
    n, rmse, used = t["n_ctrl"], t["cv_rmse"], t.scalar("n_ctrl_used")
    fig = style.figure(f"B-spline cross-validation: {name}",
                       f"{used:.0f} control points were used", 4.2)
    ax = fig.subplots()
    ax.plot(n, rmse, color=style.BLUE, lw=2, marker="o", ms=3.5)
    ax.axvline(used, color=style.ORANGE, lw=1.6)
    ax.annotate(f"used: {used:.0f}", (used, 1.0), xycoords=("data", "axes fraction"),
                xytext=(5, -4), textcoords="offset points", va="top", fontweight="bold")
    ax.set_ylim(bottom=0)
    ax.set_xlabel("Number of control points (more = less smooth)")
    ax.set_ylabel("RMSE on left-out values")
    return fig
