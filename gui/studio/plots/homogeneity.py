"""
Plots of loki_homogeneity, drawn from homogeneity_[dataset]_[parameter].csv:

    overview     original series, deseasonalized series with change points, result
    segments     size of each shift and the correction added to the series
    season       seasonal component over the year
    outliers     values replaced before the detection
    diagnostics  distribution and autocorrelation of the deseasonalized series
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import MaxNLocator

from . import series, style

COLUMNS = ("mjd", "original", "seasonal", "deseasonalized", "adjusted", "change_point")
MAX_BARS = 40                   # change points listed in the shift chart


@dataclass
class Result:
    """Columns of the CSV and what follows from them."""

    name: str
    mjd: np.ndarray
    original: np.ndarray
    seasonal: np.ndarray
    deseasonalized: np.ndarray
    adjusted: np.ndarray
    cps: np.ndarray                                   # index of each change point
    date: np.ndarray = field(init=False)
    segments: List[slice] = field(init=False)
    offsets: np.ndarray = field(init=False)           # adjusted - original per segment
    shifts: np.ndarray = field(init=False)            # shift at each change point
    corrected: bool = field(init=False)
    replaced: np.ndarray = field(init=False)          # outliers replaced before detection

    def __post_init__(self) -> None:
        self.date = style.mjd_to_date(self.mjd)
        bounds = [0, *self.cps.tolist(), len(self.mjd)]
        self.segments = [slice(a, b) for a, b in zip(bounds[:-1], bounds[1:])]
        # The median ignores single values changed by the outlier replacement.
        diff = self.adjusted - self.original
        self.offsets = np.array([series.nanmedian(diff[s]) for s in self.segments])
        self.corrected = bool(np.any(np.abs(self.offsets) > series.SAME))
        if self.corrected:
            self.shifts = self.offsets[:-1] - self.offsets[1:]
        else:                    # adjustment switched off
            means = np.array([series.nanmean(self.deseasonalized[s]) for s in self.segments])
            self.shifts = np.diff(means)
        self.replaced = np.abs(self.original - self.seasonal - self.deseasonalized) > series.SAME

    @property
    def span_days(self) -> float:
        return float(self.mjd[-1] - self.mjd[0])


def load(path: str) -> Result:
    col = series.read_columns(path, COLUMNS, "loki_homogeneity")
    stem = os.path.splitext(os.path.basename(path))[0]
    name = stem[len("homogeneity_"):] if stem.startswith("homogeneity_") else stem
    return Result(name, col["mjd"], col["original"], col["seasonal"], col["deseasonalized"],
                  col["adjusted"], np.flatnonzero(col["change_point"] == 1))


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    r = load(csv_path)
    yield "overview", overview(r)
    if len(r.cps):
        yield "segments", segments(r)
    has_season = np.nanmax(np.abs(r.seasonal), initial=0.0) > series.SAME
    if has_season and r.span_days >= 2 * series.YEAR_D:
        yield "season", series.season(r.name, r.date, r.original, r.seasonal)
    if r.replaced.any():
        yield "outliers", outliers(r)
    if np.nanstd(r.deseasonalized) > series.SAME:
        yield "diagnostics", series.diagnostics(r.name, r.mjd, r.deseasonalized,
                                               "Deseasonalized series")


# ------------------------------------------------------------------- helpers

def _change_point_lines(ax, r: Result) -> None:
    for i in r.cps:
        ax.axvline(r.date[i], color=style.INK_SOFT, lw=0.9, ls=(0, (4, 3)), zorder=2.5)


# ------------------------------------------------------------------- figures

def overview(r: Result) -> Figure:
    what = series.plural(len(r.cps), "change point") if len(r.cps) else "no change points"
    measured = int(np.isfinite(r.original).sum())       # without epochs added by gap filling
    fig = style.figure(f"Homogenization: {r.name}",
                       f"{r.date[0].astype('datetime64[D]')} to "
                       f"{r.date[-1].astype('datetime64[D]')}, {measured:,} values, {what}", 8.4)
    a, b, c = fig.subplots(3, 1, sharex=True)
    window, label = series.smoothing(r.span_days)

    for ax, y, title in ((a, r.original, "Original series"),
                         (c, r.adjusted, "Homogenized series" if r.corrected
                          else "Output series (no adjustment applied)")):
        series.raw_line(ax, r.date, y, "values")
        ax.plot(r.date, style.running_mean(r.mjd, y, window), color=style.BLUE_DARK, lw=2,
                label=label)
        ax.set_title(title)
        ax.set_ylabel("Value")
        style.legend_above(ax, 2)
    c.sharey(a)                 # same scale, so the effect of the correction is visible

    series.raw_line(b, r.date, r.deseasonalized, "values")
    for k, s in enumerate(r.segments):
        mean = series.nanmean(r.deseasonalized[s])
        end = min(s.stop, len(r.date) - 1)
        b.plot([r.date[s.start], r.date[end]], [mean, mean], color=style.ORANGE, lw=2.4,
               solid_capstyle="butt", label="segment mean" if k == 0 else None, zorder=3)
    _change_point_lines(b, r)
    b.set_title("Deseasonalized series and change points")
    b.set_ylabel("Residual")
    style.legend_above(b, 2)
    lo, hi = b.get_ylim()
    b.set_ylim(lo, hi + 0.12 * (hi - lo))
    for k, i in enumerate(r.cps, 1):
        b.annotate(str(k), (r.date[i], 1.0), xycoords=("data", "axes fraction"),
                   xytext=(4, -3), textcoords="offset points", va="top", fontsize=9,
                   fontweight="bold")

    c.set_xlim(r.date[0], r.date[-1])
    style.date_axis(c)
    for ax in (a, b):
        ax.grid(axis="x", visible=False)
    return fig


def segments(r: Result) -> Figure:
    # The largest shifts if there are too many to list, still in time order.
    order = np.sort(np.argsort(-np.abs(r.shifts))[:MAX_BARS])
    shown = r.shifts[order]
    note = "" if len(order) == len(r.shifts) else f" (largest {len(order)} of {len(r.shifts)})"
    big = int(np.argmax(np.abs(r.shifts)))
    fig = style.figure(f"Shifts and corrections: {r.name}",
                       f"Largest shift {style.signed(r.shifts[big])} on "
                       f"{r.date[r.cps[big]].astype('datetime64[D]')}",
                       max(3.8, 1.7 + 0.32 * len(order)))
    a, b = fig.subplots(1, 2, width_ratios=(1, 1.35))

    y = np.arange(len(order))
    a.barh(y, shown, height=0.56, color=[style.BLUE if v >= 0 else style.ORANGE for v in shown])
    a.axvline(0, color=style.INK_SOFT, lw=0.9)
    a.set_yticks(y, [f"{k + 1}   {r.date[r.cps[k]].astype('datetime64[D]')}" for k in order])
    a.tick_params(axis="y", length=0, labelcolor=style.INK)
    a.invert_yaxis()
    a.spines["left"].set_visible(False)
    a.grid(axis="y", visible=False)
    a.margins(x=0.24)           # room for the value labels
    a.xaxis.set_major_locator(MaxNLocator(5))
    for yy, v in zip(y, shown):
        a.annotate(style.signed(v), (v, yy), xytext=(5 if v >= 0 else -5, 0),
                   textcoords="offset points", va="center", ha="left" if v >= 0 else "right",
                   fontsize=9)
    a.set_title(("Shift at each change point" if r.corrected
                 else "Difference of segment means") + note)

    if r.corrected:
        edges = r.date[[s.start for s in r.segments] + [len(r.date) - 1]]
        b.stairs(r.offsets, edges, baseline=0, fill=True, color=style.BAND)
        b.stairs(r.offsets, edges, baseline=None, color=style.BLUE, lw=2)
        b.axhline(0, color=style.INK_SOFT, lw=0.9)
        b.set_title("Correction added to the original series")
    else:
        for s in r.segments:
            m = series.nanmean(r.deseasonalized[s])
            b.plot([r.date[s.start], r.date[s.stop - 1]], [m, m], color=style.BLUE, lw=2.4)
        b.set_title("Segment means (no correction applied)")
    b.set_xlim(r.date[0], r.date[-1])
    style.date_axis(b)
    return fig


def outliers(r: Result) -> Figure:
    n = int(r.replaced.sum())
    yearly = r.span_days >= 3 * series.YEAR_D
    fig = style.figure(f"Replaced outliers: {r.name}",
                       f"{series.plural(n, 'value')} replaced before the detection "
                       f"({100 * n / len(r.mjd):.2g} % of the series)", 5.6 if yearly else 4.0)
    axes = fig.subplots(2, 1, height_ratios=(2.4, 1)) if yearly else [fig.subplots()]
    ax = axes[0]
    y = r.original - r.seasonal
    series.raw_line(ax, r.date, y, "original minus seasonal component")
    ax.plot(r.date[r.replaced], y[r.replaced], ls="none", marker="o", ms=4,
            mfc=style.ORANGE, mec="white", mew=0.4, label="replaced")
    ax.set_xlim(r.date[0], r.date[-1])
    ax.set_ylabel("Residual")
    ax.set_title("Values and outliers")
    style.legend_above(ax, 2)
    style.date_axis(ax)
    if yearly:
        years = r.date.astype("datetime64[Y]").astype(int) + 1970
        ticks = np.arange(years[0], years[-1] + 1)
        counts = np.bincount(years[r.replaced] - years[0], minlength=len(ticks))
        axes[1].bar(ticks, counts, width=0.72, color=style.ORANGE)
        axes[1].set_xlim(ticks[0] - 0.6, ticks[-1] + 0.6)
        axes[1].xaxis.set_major_locator(MaxNLocator(12, integer=True))
        axes[1].yaxis.set_major_locator(MaxNLocator(4, integer=True))
        axes[1].grid(axis="x", visible=False)
        axes[1].set_title("Replaced values per year")
    return fig
