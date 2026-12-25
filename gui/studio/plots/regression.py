"""
Plots of loki_regression, one group for each CSV file it writes.

[dataset]_[parameter]_regression.csv:
    overview     original series with the fit, residuals
    diagnostics  distribution and autocorrelation of the residuals
[dataset]_[parameter]_prediction.csv:
    prediction   prediction with its confidence and prediction interval
[dataset]_[parameter]_regression_influence.csv:
    influence    observations that change the fit the most
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table, sibling

COLUMNS = ("mjd", "original", "fitted")
PREDICTION_COLUMNS = ("mjd", "predicted", "conf_low", "conf_high", "pred_low", "pred_high")
INFLUENCE_COLUMNS = ("mjd", "leverage", "std_residual", "cooks_distance",
                     "leverage_threshold", "cooks_threshold")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("regression", csv_path)
    kind = table_kind("regression", csv_path)
    if kind == "_prediction":
        yield "prediction", prediction(name, csv_path)
    elif kind == "_regression_influence":
        yield "influence", influence(name, csv_path)
    else:
        col = series.read_columns(csv_path, COLUMNS, "loki_regression")
        # The residual column is fitted minus original (adjustment convention).
        residual = col["original"] - col["fitted"]
        yield "overview", overview(name, col, residual)
        if np.nanstd(residual) > series.SAME:
            yield "diagnostics", series.diagnostics(name, col["mjd"], residual,
                                                   "Original minus fitted")


def overview(name: str, col: dict, residual: np.ndarray) -> Figure:
    date = style.mjd_to_date(col["mjd"])
    total = np.nansum((col["original"] - np.nanmean(col["original"])) ** 2)
    r2 = 1 - np.nansum(residual ** 2) / total if total > 0 else float("nan")
    fig, (a, b) = series.stack(f"Regression: {name}",
                               f"{series.span(date)}, {len(date):,} values, R\N{SUPERSCRIPT TWO} "
                               f"= {r2:.3f}, standard deviation of the residuals "
                               f"{np.nanstd(residual):.3g}", 2, 6.2, (1.7, 1))
    series.raw_line(a, date, col["original"], "original")
    series.line(a, date, col["fitted"], "fit", lw=2)
    a.set_title("Original series and fit")
    a.set_ylabel("Value")
    style.legend_above(a, 2)
    series.line(b, date, residual, "residual", style.BLUE, 0.9)
    series.zero_line(b)
    b.set_title("Residuals (original minus fit)")
    b.set_ylabel("Residual")
    series.finish_time((a, b), date)
    return fig


def prediction(name: str, csv_path: str) -> Figure:
    col = series.read_columns(csv_path, PREDICTION_COLUMNS, "loki_regression")
    date = style.mjd_to_date(col["mjd"])
    fig = style.figure(f"Regression prediction: {name}", series.span(date), 4.4)
    ax = fig.subplots()
    start = date[0]
    fit = sibling(csv_path, "_prediction", "_regression")
    if fit:
        past = series.read_columns(fit, COLUMNS, "loki_regression")
        # As much history as the prediction is long, twice.
        w = past["mjd"] >= past["mjd"][-1] - 2 * (col["mjd"][-1] - col["mjd"][0])
        past_date = style.mjd_to_date(past["mjd"][w])
        series.raw_line(ax, past_date, past["original"][w], "original")
        series.line(ax, past_date, past["fitted"][w], "fit", lw=2)
        start = past_date[0]
    ax.fill_between(date, col["pred_low"], col["pred_high"], color=style.ORANGE, alpha=0.15,
                    lw=0, label="interval for single values")
    ax.fill_between(date, col["conf_low"], col["conf_high"], color=style.ORANGE, alpha=0.4,
                    lw=0, label="interval for the mean")
    ax.plot(date, col["predicted"], color=style.ORANGE, lw=2, label="prediction")
    ax.set_xlim(start, date[-1])
    ax.set_ylabel("Value")
    style.legend_above(ax, 5)
    style.date_axis(ax)
    return fig


def influence(name: str, csv_path: str) -> Figure:
    t = Table(csv_path, INFLUENCE_COLUMNS, "loki_regression")
    leverage, std, cook = t["leverage"], t["std_residual"], t["cooks_distance"]
    limit = t.scalar("cooks_threshold")
    big = cook > limit
    date = style.mjd_to_date(t["mjd"])
    fig = style.figure(f"Influence of single observations: {name}",
                       f"{series.plural(int(big.sum()), 'observation')} of {len(cook):,} above "
                       f"the Cook's distance limit {limit:.3g}", 4.6)
    a, b = fig.subplots(1, 2)
    a.plot(leverage[~big], std[~big], ls="none", marker="o", ms=3, color=style.RAW, mew=0,
           label="other", rasterized=True)
    a.plot(leverage[big], std[big], ls="none", marker="o", ms=3.6, mfc=style.ORANGE,
           mec="white", mew=0.3, label="above the limit", rasterized=True)
    series.zero_line(a)
    a.axvline(t.scalar("leverage_threshold"), color=style.INK_SOFT, lw=1.1, ls=(0, (4, 3)))
    a.set_title("Leverage and residual")
    a.set_xlabel("Leverage (dashed: limit)")
    a.set_ylabel("Standardized residual")
    style.legend_above(a, 2)
    b.vlines(date, 0, cook, color=np.where(big, style.ORANGE, style.RAW), lw=0.8,
             rasterized=True)
    b.axhline(limit, color=style.INK_SOFT, lw=1.1, ls=(0, (4, 3)))
    b.set_ylim(bottom=0)
    b.set_xlim(date[0], date[-1])
    b.set_title("Cook's distance in time (dashed: limit)")
    style.date_axis(b)
    return fig
