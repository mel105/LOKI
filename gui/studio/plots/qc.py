"""
Plots of loki_qc, drawn from qc_[dataset]_[parameter]_flags.csv:

    overview      series with the flagged values, missing epochs
    coverage      share of available values by month
    distribution  histogram of the valid and flagged values, values by detector
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.dates import DateFormatter
from matplotlib.figure import Figure

from . import series, style
from .names import series_name
from .table import Table

# Bits of the flag column (loki/qc/qcFlags.hpp).
FLAG_GAP = 1
DETECTORS = ((2, "IQR"), (4, "MAD"), (8, "Z-score"))
MAX_MONTHLY_YEARS = 40


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("qc", csv_path)
    t = Table(csv_path, ("mjd", "value", "flag"), "loki_qc")
    mjd, value, flag = t["mjd"], t["value"], t["flag"].astype(int)
    gap = (flag & FLAG_GAP) > 0
    bad = (flag & sum(bit for bit, _ in DETECTORS)) > 0
    yield "overview", overview(name, mjd, value, gap, bad)
    if mjd[-1] - mjd[0] >= 2:
        yield "coverage", coverage(name, mjd, gap)
    yield "distribution", distribution(name, value, flag, gap, bad)


def overview(name: str, mjd: np.ndarray, value: np.ndarray, gap: np.ndarray,
             bad: np.ndarray) -> Figure:
    date = style.mjd_to_date(mjd)
    fig, axes = series.stack(
        f"Quality control: {name}",
        f"{series.span(date)}, {len(mjd):,} epochs, {int(gap.sum()):,} missing "
        f"({100 * gap.mean():.2g} %), {int(bad.sum()):,} flagged as outliers", 
        *((2, 5.2, (6, 1)) if gap.any() else (1, 4.4)))
    a = axes[0]
    y = np.where(gap, np.nan, value)
    series.raw_line(a, date, y, "values")
    if bad.any():
        a.plot(date[bad], y[bad], ls="none", marker="o", ms=4.5, mfc=style.ORANGE, mec="white",
               mew=0.5, label="flagged values", rasterized=bool(bad.sum() > 2000))
    a.set_title("Series and flagged values")
    a.set_ylabel("Value")
    style.legend_above(a, 2)
    # One bar for each run of missing epochs, at least one step wide.
    if not gap.any():
        series.finish_time(axes, date)
        return fig
    b = axes[1]
    step = np.median(np.diff(mjd)) if len(mjd) > 1 else 1.0
    edge = np.flatnonzero(np.diff(np.concatenate(([0], gap.astype(int), [0]))))
    for i, j in zip(edge[::2], edge[1::2]):
        lo, hi = style.mjd_to_date(np.array([mjd[i] - step / 2, mjd[j - 1] + step / 2]))
        b.axvspan(lo, hi, color=style.ORANGE, lw=1.0)
    b.set_ylim(0, 1)
    b.set_yticks([])
    b.set_title("Missing epochs")
    series.finish_time((a, b), date)
    return fig


def coverage(name: str, mjd: np.ndarray, gap: np.ndarray) -> Figure:
    date = style.mjd_to_date(mjd)
    long = mjd[-1] - mjd[0] > 90
    unit = "M" if long else "D"
    cell = date.astype(f"datetime64[{unit}]")
    first = cell[0]
    k = (cell - first).astype(int)
    total = np.bincount(k)
    have = np.bincount(k, weights=~gap)
    # The input can hold only the epochs that exist: compare with the full count too.
    step = float(np.median(np.diff(mjd)))
    starts = (first + np.arange(len(total) + 1)).astype("datetime64[s]")
    begin = np.maximum(starts[:-1], date[0].astype("datetime64[s]"))
    end = np.minimum(starts[1:], date[-1].astype("datetime64[s]"))
    expected = np.maximum((end - begin) / np.timedelta64(1, "s") / 86400 / step, 1)
    share = 100 * np.clip(have / np.maximum(expected, total), 0, 1)

    fig = style.figure(f"Data coverage: {name}",
                       f"Share of available values by {'month' if long else 'day'}, overall "
                       f"{100 * (~gap).sum() / max(len(gap), (mjd[-1] - mjd[0]) / step):.3g} %",
                       4.6 if long else 3.6)
    ax = fig.subplots()
    if long:
        months = first.astype("datetime64[M]").astype(int) + np.arange(len(total))
        year, month = months // 12 + 1970, months % 12
        grid = np.full((year[-1] - year[0] + 1, 12), np.nan)
        grid[year - year[0], month] = share
        names = [np.datetime64(f"2000-{m:02d}").astype(object).strftime("%b")
                 for m in range(1, 13)]
        image = style.heatmap(ax, grid[-MAX_MONTHLY_YEARS:], names,
                              [str(y) for y in range(year[0], year[-1] + 1)][-MAX_MONTHLY_YEARS:],
                              style.SEQUENTIAL, 0, 100, ".0f" if len(grid) <= 12 else "")
        style.colorbar(fig, image, ax, "Available [%]")
    else:
        ax.bar(first + np.arange(len(total)), share, width=0.8, color=style.BLUE)
        ax.set_ylim(0, 105)
        ax.set_ylabel("Available [%]")
        ax.grid(axis="x", visible=False)
        if len(total) <= 10:
            ax.set_xticks(first + np.arange(len(total)))
            ax.xaxis.set_major_formatter(DateFormatter("%d %b"))
        else:
            style.date_axis(ax)
    return fig


def distribution(name: str, value: np.ndarray, flag: np.ndarray, gap: np.ndarray,
                 bad: np.ndarray) -> Figure:
    ok = ~gap & np.isfinite(value)
    v = value[ok]
    std = float(np.std(v, ddof=1)) if len(v) > 1 else float("nan")
    fig = style.figure(f"Distribution of values: {name}",
                       f"{len(v):,} values, mean {np.mean(v):.4g}, median {np.median(v):.4g}, "
                       f"standard deviation {std:.3g}"
                       + ("" if bad.any() else ", no value flagged as an outlier"), 4.4)
    axes = fig.subplots(1, 2 if bad.any() else 1, squeeze=False,
                        width_ratios=(1.7, 1) if bad.any() else None)[0]
    a = axes[0]
    edges = np.histogram_bin_edges(v, bins=min(80, max(10, int(np.sqrt(len(v))))))
    a.hist([v[~bad[ok]], v[bad[ok]]], bins=edges, stacked=True, color=[style.BLUE, style.ORANGE],
           label=["valid", "flagged"], edgecolor="white", linewidth=0.3)
    a.set_title("Histogram")
    a.set_xlabel("Value")
    a.set_ylabel("Number of values")
    a.grid(axis="x", visible=False)
    if not bad.any():
        return fig
    style.legend_above(a, 2)
    b = axes[1]
    count = [int(((flag & bit) > 0).sum()) for bit, _ in DETECTORS]
    bars = b.barh([n for _, n in DETECTORS], count, color=style.ORANGE, height=0.55)
    b.bar_label(bars, [f"{c:,}" for c in count], padding=4)
    b.set_xlim(0, max(1, 1.2 * max(count)))
    b.invert_yaxis()
    b.set_title("Values flagged by each detector")
    b.set_xlabel("Number of values")
    b.grid(axis="y", visible=False)
    return fig
