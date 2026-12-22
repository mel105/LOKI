"""
Plots of loki_homogeneity, drawn from homogeneity_[dataset]_[parameter].csv:

    overview     original series, deseasonalized series with change points, result
    segments     size of each shift and the correction added to the series
    season       seasonal component over the year
    outliers     values replaced before the detection
    diagnostics  distribution and autocorrelation of the deseasonalized series
"""

from __future__ import annotations

import csv
import math
import os
from dataclasses import dataclass, field
from statistics import NormalDist
from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import FuncFormatter, MaxNLocator

from . import style

COLUMNS = ("mjd", "original", "seasonal", "deseasonalized", "adjusted", "change_point")
YEAR_D = 365.25
CSV_STEP = 1e-10                # the CSV has 10 decimals
SAME = 20 * CSV_STEP            # differences below this are rounding
MAX_ACF_LAGS = 2000
ACF_MAX_DAYS = 60.0
MAX_QQ_POINTS = 2000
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
        self.offsets = np.array([_nanmedian(diff[s]) for s in self.segments])
        self.corrected = bool(np.any(np.abs(self.offsets) > SAME))
        if self.corrected:
            self.shifts = self.offsets[:-1] - self.offsets[1:]
        else:                    # adjustment switched off
            means = np.array([_nanmean(self.deseasonalized[s]) for s in self.segments])
            self.shifts = np.diff(means)
        self.replaced = np.abs(self.original - self.seasonal - self.deseasonalized) > SAME

    @property
    def span_days(self) -> float:
        return float(self.mjd[-1] - self.mjd[0])


def _nanmedian(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.median(v)) if len(v) else math.nan


def _nanmean(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.mean(v)) if len(v) else math.nan


def _number(cell: str) -> float:
    try:
        return float(cell)
    except ValueError:           # e.g. "-nan(ind)" written on Windows
        return math.nan


def load(path: str) -> Result:
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        reader = csv.reader(f, delimiter=";")
        header = [h.strip() for h in next(reader, [])]
        missing = [c for c in COLUMNS if c not in header]
        if missing:
            raise ValueError(f"{os.path.basename(path)} is not a loki_homogeneity CSV, "
                             f"missing columns: {', '.join(missing)}.")
        rows = [[_number(c) for c in row] for row in reader if len(row) == len(header)]
    if len(rows) < 2:
        raise ValueError(f"{os.path.basename(path)} has no data.")
    data = np.array(rows, dtype=float)
    col: Dict[str, np.ndarray] = {c: data[:, header.index(c)] for c in COLUMNS}
    stem = os.path.splitext(os.path.basename(path))[0]
    name = stem[len("homogeneity_"):] if stem.startswith("homogeneity_") else stem
    return Result(name, col["mjd"], col["original"], col["seasonal"], col["deseasonalized"],
                  col["adjusted"], np.flatnonzero(col["change_point"] == 1))


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    r = load(csv_path)
    yield "overview", overview(r)
    if len(r.cps):
        yield "segments", segments(r)
    if r.span_days >= 2 * YEAR_D and np.nanmax(np.abs(r.seasonal), initial=0.0) > SAME:
        yield "season", season(r)
    if r.replaced.any():
        yield "outliers", outliers(r)
    if np.nanstd(r.deseasonalized) > SAME:
        yield "diagnostics", diagnostics(r)


# ------------------------------------------------------------------- helpers

def _duration(days: float) -> str:
    for unit, size in (("days", 1.0), ("hours", 1 / 24), ("minutes", 1 / 1440)):
        if days >= 2 * size:
            return f"{days / size:.3g} {unit}"
    return f"{days * 86400:.3g} seconds"


def _smoothing(r: Result) -> Tuple[float, str]:
    """Running-mean window: a year removes the seasonal cycle, so shifts are visible."""
    if r.span_days >= 5 * YEAR_D:
        return YEAR_D, "1-year running mean"
    window = r.span_days / 25
    return window, f"running mean ({_duration(window)})"


def _raw(ax, r: Result, y: np.ndarray, label: str) -> None:
    i = style.envelope(y)
    ax.plot(r.date[i], y[i], color=style.RAW, lw=0.6, label=label)


def _change_point_lines(ax, r: Result) -> None:
    for i in r.cps:
        ax.axvline(r.date[i], color=style.INK_SOFT, lw=0.9, ls=(0, (4, 3)), zorder=2.5)


def _plural(n: int, word: str) -> str:
    return f"{n:,} {word}" + ("" if n == 1 else "s")


# ------------------------------------------------------------------- figures

def overview(r: Result) -> Figure:
    what = _plural(len(r.cps), "change point") if len(r.cps) else "no change points"
    measured = int(np.isfinite(r.original).sum())       # without epochs added by gap filling
    fig = style.figure(f"Homogenization: {r.name}",
                       f"{r.date[0].astype('datetime64[D]')} to "
                       f"{r.date[-1].astype('datetime64[D]')}, {measured:,} values, {what}", 8.4)
    a, b, c = fig.subplots(3, 1, sharex=True)
    window, label = _smoothing(r)

    for ax, y, title in ((a, r.original, "Original series"),
                         (c, r.adjusted, "Homogenized series" if r.corrected
                          else "Output series (no adjustment applied)")):
        _raw(ax, r, y, "values")
        ax.plot(r.date, style.running_mean(r.mjd, y, window), color=style.BLUE_DARK, lw=2,
                label=label)
        ax.set_title(title)
        ax.set_ylabel("Value")
        style.legend_above(ax, 2)
    c.sharey(a)                 # same scale, so the effect of the correction is visible

    _raw(b, r, r.deseasonalized, "values")
    for k, s in enumerate(r.segments):
        mean = _nanmean(r.deseasonalized[s])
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
            m = _nanmean(r.deseasonalized[s])
            b.plot([r.date[s.start], r.date[s.stop - 1]], [m, m], color=style.BLUE, lw=2.4)
        b.set_title("Segment means (no correction applied)")
    b.set_xlim(r.date[0], r.date[-1])
    style.date_axis(b)
    return fig


def season(r: Result) -> Figure:
    fig = style.figure(f"Seasonal component: {r.name}",
                       "All years folded into one, by day of the year", 4.4)
    ax = fig.subplots()
    year = r.date.astype("datetime64[Y]")
    doy = (r.date.astype("datetime64[D]") - year.astype("datetime64[D]")).astype(int)
    doy = np.minimum(doy, 364)
    order = np.argsort(doy, kind="stable")
    parts = np.split(order, np.searchsorted(doy[order], np.arange(1, 365)))
    q = np.full((365, 3), np.nan)
    for d, idx in enumerate(parts):
        o = r.original[idx]
        o = o[np.isfinite(o)]
        if len(o):
            q[d, :2] = np.percentile(o, (5, 95))
        q[d, 2] = _nanmedian(r.seasonal[idx])
    days = np.datetime64("2001-01-01") + np.arange(365)
    ax.fill_between(days, q[:, 0], q[:, 1], color=style.BAND, lw=0,
                    label="original values, 5 to 95 %")
    ax.plot(days, q[:, 2], color=style.BLUE_DARK, lw=2, label="seasonal component")
    ax.set_xlim(days[0], days[-1])
    starts = np.arange("2001-01", "2002-01", dtype="datetime64[M]").astype("datetime64[D]")
    ax.set_xticks(starts, ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep",
                           "Oct", "Nov", "Dec"], ha="left")
    ax.grid(axis="x", visible=False)
    ax.set_ylabel("Value")
    style.legend_above(ax, 2)
    return fig


def outliers(r: Result) -> Figure:
    n = int(r.replaced.sum())
    yearly = r.span_days >= 3 * YEAR_D
    fig = style.figure(f"Replaced outliers: {r.name}",
                       f"{_plural(n, 'value')} replaced before the detection "
                       f"({100 * n / len(r.mjd):.2g} % of the series)", 5.6 if yearly else 4.0)
    axes = fig.subplots(2, 1, height_ratios=(2.4, 1)) if yearly else [fig.subplots()]
    ax = axes[0]
    y = r.original - r.seasonal
    _raw(ax, r, y, "original minus seasonal component")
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


def _acf(v: np.ndarray, lags: int) -> np.ndarray:
    v = np.where(np.isfinite(v), v - _nanmean(v), 0.0)
    size = 1 << int(math.ceil(math.log2(2 * len(v))))
    f = np.fft.rfft(v, size)
    c = np.fft.irfft(f * np.conj(f), size)[:lags + 1]
    return c / c[0]


def diagnostics(r: Result) -> Figure:
    v = r.deseasonalized[np.isfinite(r.deseasonalized)]
    mean, std = float(np.mean(v)), float(np.std(v, ddof=1))
    fig = style.figure(f"Residual diagnostics: {r.name}",
                       f"Deseasonalized series: mean {mean:.3g}, standard deviation {std:.3g}", 4.6)
    a, b, c = fig.subplots(1, 3)

    a.hist(v, bins=min(60, max(10, int(math.sqrt(len(v))))), density=True, color=style.RAW,
           edgecolor="white", lw=0.4)
    x = np.linspace(v.min(), v.max(), 300)
    a.plot(x, np.exp(-0.5 * ((x - mean) / std) ** 2) / (std * math.sqrt(2 * math.pi)),
           color=style.ORANGE, lw=2, label="normal distribution")
    a.set_title("Distribution")
    a.set_xlabel("Residual")
    a.set_yticks([])
    a.spines["left"].set_visible(False)
    a.set_ylim(0, a.get_ylim()[1] * 1.14)
    a.legend(loc="upper right", borderaxespad=0.1, handlelength=1.4)

    n = min(len(v), MAX_QQ_POINTS)
    p = (np.arange(1, n + 1) - 0.5) / n
    theory = np.array([NormalDist().inv_cdf(pp) for pp in p])
    b.plot(theory, np.quantile(v, p), ls="none", marker="o", ms=3, color=style.BLUE, mew=0)
    ends = np.array([theory[0], theory[-1]])
    b.plot(ends, mean + std * ends, color=style.ORANGE, lw=1.8)
    b.set_title("Normal Q-Q")
    b.set_xlabel("Normal quantile")
    b.set_ylabel("Residual quantile")

    step = float(np.median(np.diff(r.mjd)))
    lags = max(1, min(len(r.mjd) // 4, int(ACF_MAX_DAYS / step), MAX_ACF_LAGS))
    unit, size = next(((u, s) for u, s in (("days", 1.0), ("hours", 1 / 24), ("minutes", 1 / 1440))
                       if lags * step >= 2 * s), ("seconds", 1 / 86400))
    c.axhspan(-1.96 / math.sqrt(len(v)), 1.96 / math.sqrt(len(v)), color=style.GRID, lw=0)
    c.axhline(0, color=style.INK_SOFT, lw=0.9)
    c.plot(np.arange(lags + 1) * step / size, _acf(r.deseasonalized, lags), color=style.BLUE, lw=2)
    c.set_title("Autocorrelation")
    c.set_xlabel(f"Lag [{unit}]")
    c.set_xlim(0, lags * step / size)
    c.yaxis.set_major_formatter(FuncFormatter(lambda t, _: f"{t:.1f}"))
    return fig
