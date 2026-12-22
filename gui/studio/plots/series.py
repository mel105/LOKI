"""Reading of LOKI time-series CSV files and figures shared by several programs."""

from __future__ import annotations

import csv
import math
import os
from statistics import NormalDist
from typing import Dict, List, Sequence, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import FuncFormatter

from . import style

YEAR_D = 365.25
CSV_STEP = 1e-10                # the CSV files have 10 decimals
SAME = 20 * CSV_STEP            # differences below this are rounding
MAX_ACF_LAGS = 2000
ACF_MAX_DAYS = 60.0
MAX_QQ_POINTS = 2000


def nanmedian(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.median(v)) if len(v) else math.nan


def nanmean(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.mean(v)) if len(v) else math.nan


def number(cell: str) -> float:
    try:
        return float(cell)
    except ValueError:           # e.g. "-nan(ind)" written on Windows
        return math.nan


def read_columns(path: str, columns: Sequence[str], program: str) -> Dict[str, np.ndarray]:
    """Named columns of a semicolon CSV; cells that are not numbers become NaN."""
    base = os.path.basename(path)
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        reader = csv.reader(f, delimiter=";")
        header: List[str] = [h.strip() for h in next(reader, [])]
        missing = [c for c in columns if c not in header]
        if missing:
            raise ValueError(f"{base} is not a {program} CSV, "
                             f"missing columns: {', '.join(missing)}.")
        rows = [[number(c) for c in row] for row in reader if len(row) == len(header)]
    if len(rows) < 2:
        raise ValueError(f"{base} has no data.")
    data = np.array(rows, dtype=float)
    return {c: data[:, header.index(c)] for c in columns}


def duration(days: float) -> str:
    for unit, size in (("days", 1.0), ("hours", 1 / 24), ("minutes", 1 / 1440)):
        if days >= 2 * size:
            return f"{days / size:.3g} {unit}"
    return f"{days * 86400:.3g} seconds"


def smoothing(span_days: float) -> Tuple[float, str]:
    """Running-mean window: a year removes the seasonal cycle, so shifts are visible."""
    if span_days >= 5 * YEAR_D:
        return YEAR_D, "1-year running mean"
    window = span_days / 25
    return window, f"running mean ({duration(window)})"


def raw_line(ax, date: np.ndarray, y: np.ndarray, label: str) -> None:
    i = style.envelope(y)
    ax.plot(date[i], y[i], color=style.RAW, lw=0.6, label=label)


def plural(n: int, word: str) -> str:
    return f"{n:,} {word}" + ("" if n == 1 else "s")


def season(name: str, date: np.ndarray, original: np.ndarray, seasonal: np.ndarray) -> Figure:
    fig = style.figure(f"Seasonal component: {name}",
                       "All years folded into one, by day of the year", 4.4)
    ax = fig.subplots()
    year = date.astype("datetime64[Y]")
    doy = (date.astype("datetime64[D]") - year.astype("datetime64[D]")).astype(int)
    doy = np.minimum(doy, 364)
    order = np.argsort(doy, kind="stable")
    parts = np.split(order, np.searchsorted(doy[order], np.arange(1, 365)))
    q = np.full((365, 3), np.nan)
    for d, idx in enumerate(parts):
        o = original[idx]
        o = o[np.isfinite(o)]
        if len(o):
            q[d, :2] = np.percentile(o, (5, 95))
        q[d, 2] = nanmedian(seasonal[idx])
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


def _acf(v: np.ndarray, lags: int) -> np.ndarray:
    v = np.where(np.isfinite(v), v - nanmean(v), 0.0)
    size = 1 << int(math.ceil(math.log2(2 * len(v))))
    f = np.fft.rfft(v, size)
    c = np.fft.irfft(f * np.conj(f), size)[:lags + 1]
    return c / c[0]


def diagnostics(name: str, mjd: np.ndarray, residual: np.ndarray, what: str) -> Figure:
    v = residual[np.isfinite(residual)]
    mean, std = float(np.mean(v)), float(np.std(v, ddof=1))
    fig = style.figure(f"Residual diagnostics: {name}",
                       f"{what}: mean {mean:.3g}, standard deviation {std:.3g}", 4.6)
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

    step = float(np.median(np.diff(mjd)))
    lags = max(1, min(len(mjd) // 4, int(ACF_MAX_DAYS / step), MAX_ACF_LAGS))
    unit, size = next(((u, s) for u, s in (("days", 1.0), ("hours", 1 / 24), ("minutes", 1 / 1440))
                       if lags * step >= 2 * s), ("seconds", 1 / 86400))
    c.axhspan(-1.96 / math.sqrt(len(v)), 1.96 / math.sqrt(len(v)), color=style.GRID, lw=0)
    c.axhline(0, color=style.INK_SOFT, lw=0.9)
    c.plot(np.arange(lags + 1) * step / size, _acf(residual, lags), color=style.BLUE, lw=2)
    c.set_title("Autocorrelation")
    c.set_xlabel(f"Lag [{unit}]")
    c.set_xlim(0, lags * step / size)
    c.yaxis.set_major_formatter(FuncFormatter(lambda t, _: f"{t:.1f}"))
    return fig
