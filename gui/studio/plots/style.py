"""Shared look of the LOKI plots: colours, fonts, axes and helpers."""

from __future__ import annotations

from typing import List, Optional

import matplotlib
import numpy as np
from matplotlib.dates import AutoDateLocator, ConciseDateFormatter
from matplotlib.figure import Figure

INK = "#191919"
INK_SOFT = "#666666"
GRID = "#e6e6e6"
RAW = "#a9c4e4"            # dense raw data, kept behind the lines that matter
BLUE = "#257de0"
BLUE_DARK = "#0f4a96"
ORANGE = "#f47230"
BAND = "#dce9f8"

WIDTH_IN = 11.0
DPI = 160
MAX_SERIES_POINTS = 6000   # line points per series; see envelope()

_RC = {
    "figure.dpi": DPI, "savefig.dpi": DPI,
    "figure.facecolor": "white", "savefig.facecolor": "white",
    "font.family": "sans-serif", "font.sans-serif": ["DejaVu Sans"], "font.size": 10,
    "text.color": INK, "axes.labelcolor": INK_SOFT,
    "axes.edgecolor": "#b5b5b5", "axes.linewidth": 0.8,
    "axes.spines.top": False, "axes.spines.right": False,
    "axes.titlesize": 11, "axes.titleweight": "bold", "axes.titlelocation": "left",
    "axes.titlepad": 8,
    "axes.grid": True, "axes.axisbelow": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "xtick.color": "#b5b5b5", "ytick.color": "#b5b5b5",
    "xtick.labelcolor": INK_SOFT, "ytick.labelcolor": INK_SOFT,
    "legend.frameon": False, "legend.fontsize": 9,
    "lines.solid_capstyle": "round", "lines.solid_joinstyle": "round",
    "svg.fonttype": "none", "pdf.fonttype": 42,
}


def context():
    return matplotlib.rc_context(_RC)


def figure(title: str, subtitle: str, height_in: float) -> Figure:
    """Figure with a left-aligned title and a one-line summary under it.

    Figure is used directly instead of pyplot: no GUI backend, no global state.
    """
    fig = Figure(figsize=(WIDTH_IN, height_in), layout="constrained")
    top = 0.62 / height_in
    fig.get_layout_engine().set(rect=(0.005, 0.005, 0.99, 0.985 - top), h_pad=0.08, w_pad=0.08)
    fig.text(0.012, 1 - 0.13 / height_in, title, fontsize=14, fontweight="bold", va="top")
    fig.text(0.012, 1 - 0.41 / height_in, subtitle, fontsize=10, color=INK_SOFT, va="top")
    return fig


def date_axis(ax) -> None:
    locator = AutoDateLocator(minticks=5, maxticks=12)
    ax.xaxis.set_major_locator(locator)
    ax.xaxis.set_major_formatter(ConciseDateFormatter(locator, show_offset=False))
    ax.grid(axis="x", visible=False)


def legend_above(ax, ncols: int) -> None:
    """Legend in the title row, right side: it never covers the data."""
    ax.legend(loc="lower right", bbox_to_anchor=(1.0, 1.0), ncols=ncols,
              borderaxespad=0.2, handlelength=1.8, columnspacing=1.4)


def mjd_to_date(mjd: np.ndarray) -> np.ndarray:
    ms = np.round(np.asarray(mjd, dtype=float) * 86_400_000.0).astype("int64")
    return np.datetime64("1858-11-17T00:00:00", "ms") + ms.astype("timedelta64[ms]")


def envelope(y: np.ndarray, max_points: int = MAX_SERIES_POINTS) -> np.ndarray:
    """Indices that keep the minimum and maximum of each bin of a long series.

    The line looks the same as with all points, extremes included, and vector
    files (PDF, SVG) stay small.
    """
    n = len(y)
    if n <= max_points:
        return np.arange(n)
    edges = np.linspace(0, n, max_points // 2 + 1).astype(int)
    keep: List[int] = [0, n - 1]
    for a, b in zip(edges[:-1], edges[1:]):
        part = y[a:b]
        if np.isnan(part).all():
            keep.append(a)          # keep the gap
            continue
        keep.append(a + int(np.nanargmin(part)))
        keep.append(a + int(np.nanargmax(part)))
    return np.unique(keep)


def running_mean(t: np.ndarray, y: np.ndarray, window: float) -> np.ndarray:
    """Centred mean over a time window (same unit as t); NaN values are skipped.

    Works on unevenly sampled series. Points less than half a window from an end
    of the series get NaN, where the mean would be one-sided.
    """
    ok = np.isfinite(y)
    csum = np.concatenate(([0.0], np.cumsum(np.where(ok, y, 0.0))))
    cnt = np.concatenate(([0], np.cumsum(ok)))
    lo = np.searchsorted(t, t - window / 2, side="left")
    hi = np.searchsorted(t, t + window / 2, side="right")
    n = cnt[hi] - cnt[lo]
    out = np.full(len(y), np.nan)
    np.divide(csum[hi] - csum[lo], n, out=out, where=n > 0)
    out[(t < t[0] + window / 2) | (t > t[-1] - window / 2)] = np.nan
    return out


def signed(v: float, digits: Optional[int] = 3) -> str:
    """Number with an explicit sign and a true minus."""
    return f"{v:+.{digits}g}".replace("-", "\N{MINUS SIGN}")
