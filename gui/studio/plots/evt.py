"""
Plots of loki_evt, the same set for the two methods it can write:

evt_[dataset]_[parameter]_pot.csv (values above a threshold, GPD) and
evt_[dataset]_[parameter]_block_maxima.csv (maximum of each block, GEV):
    pot_threshold           choice of the threshold (only the threshold method)
    [method]_fit            distribution function and QQ plot of the fit
    [method]_return_levels  value exceeded once in the given time
"""

from __future__ import annotations

import math
from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import FuncFormatter

from . import series, style
from .names import series_name, table_kind
from .table import Table

EXPONENTIAL = 1e-9              # |xi| below this is the exponential (Gumbel) case


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("evt", csv_path)
    pot = table_kind("evt", csv_path) == "_pot"
    t = Table(csv_path, ("value", "xi", "sigma", "threshold" if pot else "mu"), "loki_evt")
    if pot and "candidate" in t:
        yield "pot_threshold", threshold(name, t)
    kind = "pot" if pot else "block_maxima"
    yield f"{kind}_fit", fit(name, t, pot)
    if "return_period" in t:
        yield f"{kind}_return_levels", return_levels(name, t, pot)


def _label(t: Table, pot: bool) -> str:
    base = f"shape \N{GREEK SMALL LETTER XI} = {t.scalar('xi'):.3g}, scale {t.scalar('sigma'):.3g}"
    return (f"GPD, {base}, threshold {t.scalar('threshold'):.4g}" if pot
            else f"GEV, {base}, location {t.scalar('mu'):.4g}")


def _cdf(x: np.ndarray, t: Table, pot: bool) -> np.ndarray:
    xi, sigma = t.scalar("xi"), t.scalar("sigma")
    z = (x - t.scalar("threshold" if pot else "mu")) / sigma
    if abs(xi) < EXPONENTIAL:
        tail = np.exp(-z)
    else:
        base = np.maximum(1 + xi * z, 0)
        with np.errstate(divide="ignore"):
            tail = base ** (-1 / xi)
    return 1 - tail if pot else np.exp(-tail)


def _quantile(p: np.ndarray, t: Table, pot: bool) -> np.ndarray:
    xi, sigma = t.scalar("xi"), t.scalar("sigma")
    y = 1 - p if pot else -np.log(p)
    z = -np.log(y) if abs(xi) < EXPONENTIAL else (y ** (-xi) - 1) / xi
    return t.scalar("threshold" if pot else "mu") + sigma * z


def threshold(name: str, t: Table) -> Figure:
    u = t["candidate"]
    used = t.scalar("threshold")
    fig = style.figure(f"Choice of the threshold: {name}",
                       f"Used threshold {used:.4g} (orange). A good threshold lies where the "
                       "mean excess is a straight line", 7.4)
    axes = fig.subplots(3, 1, sharex=True)
    for ax, key, title in zip(axes, ("mean_excess", "candidate_sigma", "candidate_xi"),
                              ("Mean excess over the threshold", "Scale of the fitted GPD",
                               "Shape \N{GREEK SMALL LETTER XI} of the fitted GPD")):
        ax.plot(u, t[key], color=style.BLUE, lw=1.6, marker="o", ms=3)
        ax.axvline(used, color=style.ORANGE, lw=1.6)
        ax.set_title(title)
    series.zero_line(axes[2])
    axes[2].set_xlabel("Threshold")
    return fig


def fit(name: str, t: Table, pot: bool) -> Figure:
    v = np.sort(t["value"][np.isfinite(t["value"])])
    n = len(v)
    if pot:                     # the table holds the excesses over the threshold
        v = v + t.scalar("threshold")
    p = (np.arange(1, n + 1) - 0.5) / n
    what = "values above the threshold" if pot else "block maxima"
    fig = style.figure(f"Extreme values: {name}", f"{n:,} {what}. {_label(t, pot)}", 4.6)
    a, b = fig.subplots(1, 2)
    grid = np.linspace(v[0], v[-1], 300)
    a.plot(v, p, ls="none", marker="o", ms=3.5, color=style.BLUE, mew=0, label="data",
           rasterized=n > 5000)
    a.plot(grid, _cdf(grid, t, pot), color=style.ORANGE, lw=2, label="fit")
    a.set_ylim(0, 1.02)
    a.set_title("Distribution function")
    a.set_xlabel("Value")
    a.set_ylabel("Share of smaller values")
    style.legend_above(a, 2)
    q = _quantile(p, t, pot)
    lim = np.array([min(q[0], v[0]), max(q[-1], v[-1])])
    b.plot(lim, lim, color=style.INK_SOFT, lw=1.2)
    b.plot(q, v, ls="none", marker="o", ms=3.5, color=style.BLUE, mew=0, rasterized=n > 5000)
    b.set_title("QQ plot (points on the line = good fit)")
    b.set_xlabel("Quantile of the fit")
    b.set_ylabel("Quantile of the data")
    return fig


def return_levels(name: str, t: Table, pot: bool) -> Figure:
    period, x = t["return_period"], t["estimate"]
    lo, hi = t["lower_ci"], t["upper_ci"]
    unit = t.label("time_unit", "time units")
    fig = style.figure(f"Return levels: {name}",
                       f"Value exceeded on average once in the given time. {_label(t, pot)}", 4.6)
    ax = fig.subplots()
    ok = np.isfinite(lo) & np.isfinite(hi)
    if np.any(hi[ok] - lo[ok] > series.SAME * np.maximum(1, np.abs(x[ok]))):
        ax.fill_between(period, lo, hi, color=style.BAND, lw=0, label="confidence interval")
        ax.plot(period, x, color=style.BLUE, lw=2, marker="o", ms=5, label="estimate")
        style.legend_above(ax, 2)
    else:
        ax.plot(period, x, color=style.BLUE, lw=2, marker="o", ms=5)
    ax.set_xscale("log")
    if period.max() < 1e6:
        ax.xaxis.set_major_formatter(FuncFormatter(lambda v, _: f"{v:g}"))
    ax.annotate(f"{x[-1]:.4g}", (period[-1], x[-1]), xytext=(0, 7),
                textcoords="offset points", ha="right", fontweight="bold")
    ax.set_xlabel(f"Return period [{unit}], log scale")
    ax.set_ylabel("Value")
    if math.isfinite(math.log10(max(period.min(), 1e-300))):
        ax.set_xlim(period.min(), period.max() * 1.02)
    return fig
