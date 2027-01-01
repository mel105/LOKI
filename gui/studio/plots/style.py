"""Shared look of the LOKI plots: colours, fonts, axes and helpers."""

from __future__ import annotations

import re
from typing import List, Optional, Sequence

import matplotlib
import numpy as np
from matplotlib.colorbar import Colorbar
from matplotlib.colors import LinearSegmentedColormap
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
# Identity colours, used in this order (checked for colour-blind readers).
CATEGORICAL = (BLUE, ORANGE, "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647")

WIDTH_IN = 11.0
DPI = 160
SEQUENTIAL = LinearSegmentedColormap.from_list(
    "loki_sequential", ["#eef5fe", "#9dc8f7", "#519ced", BLUE, "#1757ac", "#0e3d7e"])
DIVERGING = LinearSegmentedColormap.from_list(
    "loki_diverging", ["#0f4a96", "#519ced", "#cce3fd", "#efefef", "#fbd3c0", ORANGE, "#9c3f0f"])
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
    fig.text(0.012, 1 - 0.41 / height_in, minus(subtitle), fontsize=10, color=INK_SOFT, va="top")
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


def heatmap(ax, values: np.ndarray, columns: Sequence[str], rows: Sequence[str],
            cmap, vmin: float, vmax: float, fmt: str = ""):
    """Matrix as coloured cells, first row on top; fmt writes the numbers into them."""
    image = ax.imshow(values, cmap=cmap, vmin=vmin, vmax=vmax, aspect="auto",
                      interpolation="nearest")
    ax.set_xticks(np.arange(len(columns)), columns)
    ax.set_yticks(np.arange(len(rows)), rows)
    ax.tick_params(length=0, labelcolor=INK)
    ax.grid(visible=False)
    for side in ax.spines.values():
        side.set_visible(False)
    if fmt:
        for (i, j), v in np.ndenumerate(values):
            if np.isfinite(v):
                r, g, b, _ = cmap((v - vmin) / (vmax - vmin) if vmax > vmin else 0.5)
                dark = 0.299 * r + 0.587 * g + 0.114 * b < 0.55
                text = format(v + 0.0, fmt)
                text = text[1:] if text.strip("-0.") == "" and text[0] == "-" else text
                ax.text(j, i, minus(text), ha="center",
                        va="center", fontsize=9, color="white" if dark else INK)
    return image


def colorbar(fig: Figure, image, ax, label: str) -> Colorbar:
    bar = fig.colorbar(image, ax=ax, pad=0.015, aspect=28)
    bar.set_label(label)
    bar.outline.set_visible(False)
    return bar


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


def minus(text: str) -> str:
    """Text with true minus signs in its numbers; dates and names stay as they are."""
    return re.sub(r"(?<!\w)-(?=\d)|(?<=\de)-(?=\d)", "\N{MINUS SIGN}", text)


def signed(v: float, digits: Optional[int] = 3) -> str:
    """Number with an explicit sign and a true minus."""
    return f"{v:+.{digits}g}".replace("-", "\N{MINUS SIGN}")
