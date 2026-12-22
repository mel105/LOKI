"""
Plots of loki_outlier, drawn from [dataset]_[parameter]_outlier.csv or, for the
hat matrix method, [dataset]_[parameter]_hat_matrix.csv:

    overview     original series with outliers, deseasonalized series, cleaned series
    detail       original and cleaned values around the largest outliers
    counts       share of outliers in each year and each month
    hat_matrix   leverage and its threshold (hat matrix method only)
    season       seasonal component over the year
    diagnostics  distribution and autocorrelation of the deseasonalized series
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from typing import Iterator, List, Optional, Tuple

import numpy as np
from matplotlib.dates import AutoDateLocator, ConciseDateFormatter
from matplotlib.figure import Figure
from matplotlib.ticker import MaxNLocator

from . import series, style

COLUMNS = ("mjd", "original", "residual", "cleaned", "seasonal", "outlier_flag")
HAT_COLUMNS = ("leverage", "threshold")
SUFFIX = "_outlier"
HAT_SUFFIX = "_hat_matrix"

N_DETAIL = 4                    # windows in the detail figure
DETAIL_HALF_WIDTH = 30          # samples shown on each side of the outlier
MIN_YEARS_FOR_MONTHS = 2        # shorter series do not cover the months evenly


@dataclass
class Result:
    """Columns of the CSV and what follows from them."""

    name: str
    mjd: np.ndarray
    original: np.ndarray
    residual: np.ndarray
    cleaned: np.ndarray
    seasonal: np.ndarray
    flagged: np.ndarray
    leverage: Optional[np.ndarray] = None
    threshold: float = 0.0
    date: np.ndarray = field(init=False)

    def __post_init__(self) -> None:
        self.date = style.mjd_to_date(self.mjd)

    @property
    def span_days(self) -> float:
        return float(self.mjd[-1] - self.mjd[0])

    @property
    def deseasonalized(self) -> bool:
        return bool(np.nanmax(np.abs(self.seasonal), initial=0.0) > series.SAME)


def load(path: str) -> Result:
    stem = os.path.splitext(os.path.basename(path))[0]
    hat = stem.endswith(HAT_SUFFIX)
    col = series.read_columns(path, COLUMNS + (HAT_COLUMNS if hat else ()), "loki_outlier")
    r = Result(stem[:-len(HAT_SUFFIX if hat else SUFFIX)], col["mjd"], col["original"],
               col["residual"], col["cleaned"], col["seasonal"], col["outlier_flag"] == 1)
    if hat:
        r.leverage = col["leverage"]
        r.threshold = float(col["threshold"][0])
    return r


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    r = load(csv_path)
    yield "overview", overview(r)
    if r.flagged.any():
        yield "detail", detail(r)
        if r.span_days >= MIN_YEARS_FOR_MONTHS * series.YEAR_D:
            yield "counts", counts(r)
    if r.leverage is not None:
        yield "hat_matrix", hat_matrix(r)
    if r.deseasonalized and r.span_days >= 2 * series.YEAR_D:
        yield "season", series.season(r.name, r.date, r.original, r.seasonal)
    if np.nanstd(r.residual) > series.SAME:
        yield "diagnostics", series.diagnostics(
            r.name, r.mjd, r.residual,
            "Deseasonalized series, outliers included" if r.deseasonalized
            else "Original series, outliers included")


# ------------------------------------------------------------------- helpers

def _markers(ax, r: Result, y: np.ndarray, label: str = "outliers") -> None:
    ax.plot(r.date[r.flagged], y[r.flagged], ls="none", marker="o", ms=3.6,
            mfc=style.ORANGE, mec="white", mew=0.3, label=label)


def _share(r: Result) -> str:
    n = int(r.flagged.sum())
    return f"{series.plural(n, 'outlier')} ({100 * n / len(r.mjd):.2g} % of the series)"


def _largest(r: Result) -> List[int]:
    """Largest outliers whose windows do not overlap, in time order."""
    centre = series.nanmedian(r.residual)
    size = np.where(r.flagged & np.isfinite(r.residual), np.abs(r.residual - centre), -1.0)
    picked: List[int] = []
    for i in np.argsort(-size):
        if size[i] < 0 or len(picked) == N_DETAIL:
            break
        if all(abs(int(i) - p) > 2 * DETAIL_HALF_WIDTH for p in picked):
            picked.append(int(i))
    return sorted(picked)


# ------------------------------------------------------------------- figures

def overview(r: Result) -> Figure:
    fig = style.figure(f"Outlier detection: {r.name}",
                       f"{r.date[0].astype('datetime64[D]')} to "
                       f"{r.date[-1].astype('datetime64[D]')}, {len(r.mjd):,} values, "
                       f"{_share(r)}", 8.4 if r.deseasonalized else 6.0)
    n_rows = 3 if r.deseasonalized else 2
    axes = fig.subplots(n_rows, 1, sharex=True)
    top, last = axes[0], axes[-1]

    series.raw_line(top, r.date, r.original, "values")
    _markers(top, r, r.original)
    top.set_title("Original series")
    top.set_ylabel("Value")
    style.legend_above(top, 2)

    if r.deseasonalized:
        mid = axes[1]
        n_entries = 2
        accepted = r.residual[~r.flagged & np.isfinite(r.residual)]
        # The hat matrix judges each value with its neighbours, so it has no such range.
        if r.leverage is None and len(accepted) and r.flagged.any():
            mid.axhspan(accepted.min(), accepted.max(), color=style.GRID, lw=0, zorder=0.5,
                        label="range of accepted values")
            n_entries = 3
        series.raw_line(mid, r.date, r.residual, "values")
        _markers(mid, r, r.residual)
        mid.set_title("Deseasonalized series")
        mid.set_ylabel("Residual")
        style.legend_above(mid, n_entries)

    window, label = series.smoothing(r.span_days)
    series.raw_line(last, r.date, r.cleaned, "values")
    last.plot(r.date, style.running_mean(r.mjd, r.cleaned, window), color=style.BLUE_DARK, lw=2,
              label=label)
    last.set_title("Cleaned series")
    last.set_ylabel("Value")
    style.legend_above(last, 2)
    last.sharey(top)            # same scale, so the effect of the cleaning is visible

    last.set_xlim(r.date[0], r.date[-1])
    style.date_axis(last)
    for ax in axes[:-1]:
        ax.grid(axis="x", visible=False)
    return fig


def detail(r: Result) -> Figure:
    picked = _largest(r)
    n_rows = (len(picked) + 1) // 2
    fig = style.figure(f"Largest outliers: {r.name}",
                       f"{DETAIL_HALF_WIDTH} values before and after each one", 1.0 + 2.7 * n_rows)
    axes = fig.subplots(n_rows, 2, squeeze=False).ravel()
    for ax, i in zip(axes, picked):
        w = slice(max(0, i - DETAIL_HALF_WIDTH), i + DETAIL_HALF_WIDTH + 1)
        date, flagged = r.date[w], r.flagged[w]
        ax.plot(date, r.original[w], color=style.RAW, lw=1.6, label="original")
        ax.plot(date, r.cleaned[w], color=style.BLUE_DARK, lw=1.8, label="cleaned")
        ax.plot(date[flagged], r.original[w][flagged], ls="none", marker="o", ms=6,
                mfc=style.ORANGE, mec="white", mew=0.7, label="outliers")
        ax.set_title(str(r.date[i].astype("datetime64[D]")))
        ax.set_xlim(date[0], date[-1])
        locator = AutoDateLocator(minticks=3, maxticks=6)
        ax.xaxis.set_major_locator(locator)
        ax.xaxis.set_major_formatter(ConciseDateFormatter(locator, show_offset=False))
        ax.yaxis.set_major_locator(MaxNLocator(5))
        ax.grid(axis="x", visible=False)
    for ax in axes[len(picked):]:
        ax.set_visible(False)
    style.legend_above(axes[min(1, len(picked) - 1)], 3)
    return fig


def counts(r: Result) -> Figure:
    fig = style.figure(f"When outliers occur: {r.name}", _share(r), 4.0)
    a, b = fig.subplots(1, 2, width_ratios=(1.6, 1), sharey=True)
    years = r.date.astype("datetime64[Y]").astype(int) + 1970
    months = r.date.astype("datetime64[M]").astype(int) % 12

    for ax, key, ticks in ((a, years, np.arange(years[0], years[-1] + 1)),
                           (b, months, np.arange(12))):
        total = np.bincount(key - ticks[0], minlength=len(ticks))
        hits = np.bincount(key[r.flagged] - ticks[0], minlength=len(ticks))
        share = np.divide(100.0 * hits, total, out=np.zeros(len(ticks)), where=total > 0)
        ax.bar(ticks, share, width=0.72, color=style.ORANGE)
        ax.set_xlim(ticks[0] - 0.6, ticks[-1] + 0.6)
        ax.grid(axis="x", visible=False)
    a.xaxis.set_major_locator(MaxNLocator(10, integer=True))
    a.set_title("By year")
    a.set_ylabel("Outliers [% of values]")
    b.set_xticks(np.arange(12), list("JFMAMJJASOND"))
    b.set_title("By month")
    return fig


def hat_matrix(r: Result) -> Figure:
    fig = style.figure(f"Leverage: {r.name}",
                       f"Values above the threshold {r.threshold:.3g} are outliers", 3.8)
    ax = fig.subplots()
    series.raw_line(ax, r.date, r.leverage, "leverage")
    _markers(ax, r, r.leverage)
    ax.axhline(r.threshold, color=style.INK_SOFT, lw=1.1, ls=(0, (4, 3)), label="threshold")
    ax.set_ylim(bottom=0)
    ax.set_xlim(r.date[0], r.date[-1])
    ax.set_ylabel("Leverage")
    style.legend_above(ax, 3)
    style.date_axis(ax)
    return fig
