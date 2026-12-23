"""
Plots of loki_simulate, one group for each CSV file it writes.

simulate_[dataset]_[parameter]_envelope.csv:
    envelope    range of all simulated series
simulate_[dataset]_[parameter]_summary.csv:
    replicas    first simulated series
    statistics  mean, standard deviation and ACF of the simulated series
    parameters  estimated parameters with their intervals
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table

SHOWN_REPLICAS = 5


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("simulate", csv_path)
    if table_kind("simulate", csv_path) == "_envelope":
        yield "envelope", envelope(name, Table(
            csv_path, ("t", "p05", "p25", "p50", "p75", "p95"), "loki_simulate"))
        return
    t = Table(csv_path, ("sim_1", "sim_mean", "sim_std", "acf_sim"), "loki_simulate")
    yield "replicas", replicas(name, t)
    yield "statistics", statistics(name, t)
    if "parameter" in t:
        yield "parameters", parameters(name, t)


def envelope(name: str, t: Table) -> Figure:
    k = t["t"]
    fig = style.figure(f"Simulation: {name}", f"{len(k):,} steps in each simulated series", 4.6)
    ax = fig.subplots()
    ax.fill_between(k, t["p05"], t["p95"], color=style.BAND, lw=0, label="90 % of simulations")
    ax.fill_between(k, t["p25"], t["p75"], color="#9dc8f7", lw=0, label="50 % of simulations")
    i = style.envelope(t["p50"])
    ax.plot(k[i], t["p50"][i], color=style.BLUE_DARK, lw=1.4, label="median")
    if "original" in t:
        y = t["original"]
        i = style.envelope(y)
        ax.plot(k[i], y[i], color=style.ORANGE, lw=0.8, label="original series")
    ax.set_xlim(k[0], k[-1])
    ax.set_xlabel("Step")
    ax.set_ylabel("Value")
    style.legend_above(ax, 4)
    return fig


def replicas(name: str, t: Table) -> Figure:
    runs = t.numbered("sim_")
    shown = runs[:SHOWN_REPLICAS]
    fig = style.figure(f"Simulated series: {name}",
                       f"First {len(shown)} of {len(t['sim_mean']):,}, model "
                       f"{t.label('model')}", 1.0 + 1.25 * len(shown))
    axes = fig.subplots(len(shown), 1, sharex=True, sharey=True, squeeze=False)[:, 0]
    for k, (ax, y) in enumerate(zip(axes, shown)):
        i = style.envelope(y)
        ax.plot(i + 1, y[i], color=style.BLUE, lw=0.8)
        ax.set_ylabel(f"No. {k + 1}")
        ax.set_xlim(1, len(y))
    axes[-1].set_xlabel("Step")
    return fig


def statistics(name: str, t: Table) -> Figure:
    fig = style.figure(f"Statistics of the simulated series: {name}",
                       f"{len(t['sim_mean']):,} simulated series", 4.2)
    a, b, c = fig.subplots(1, 3, width_ratios=(1, 1, 1.4))
    for ax, key, title in ((a, "sim_mean", "Mean"), (b, "sim_std", "Standard deviation")):
        v = t[key]
        ax.hist(v, bins=min(40, max(8, int(np.sqrt(len(v))))), color=style.BLUE,
                edgecolor="white", linewidth=0.4)
        ax.axvline(np.median(v), color=style.ORANGE, lw=1.8)
        ax.set_title(style.minus(f"{title}, median {np.median(v):.4g}"))
        ax.set_xlabel(title)
        ax.locator_params(axis="x", nbins=4)
        ax.grid(axis="x", visible=False)
    a.set_ylabel("Number of series")
    sim = t["acf_sim"]
    series.zero_line(c)
    c.plot(np.arange(len(sim)), sim, color=style.BLUE, lw=2, label="simulated")
    if "acf_original" in t:
        y = t["acf_original"]
        c.plot(np.arange(len(y)), y, color=style.ORANGE, lw=2, label="original")
        style.legend_above(c, 2)
    c.set_title("Autocorrelation")
    c.set_xlabel("Lag [steps]")
    return fig


def parameters(name: str, t: Table) -> Figure:
    what = t.text("parameter")
    x, lo, hi = t["estimate"], t["lower_ci"], t["upper_ci"]
    fig = style.figure(f"Estimated parameters: {name}",
                       "Point: estimate, line: confidence interval from the simulations",
                       1.2 + 0.95 * len(what))
    axes = fig.subplots(len(what), 1, squeeze=False)[:, 0]
    # Each parameter has its own unit, so each one gets its own axis.
    for ax, n, v, a, b in zip(axes, what, x, lo, hi):
        ax.plot([a, b], [0, 0], color=style.BLUE, lw=3, solid_capstyle="round")
        ax.plot([v], [0], marker="o", ms=9, mfc=style.ORANGE, mec="white")
        ax.set_yticks([0], [n])
        ax.set_ylim(-1, 1)
        ax.set_title(style.minus(f"{v:.4g}   ({a:.4g} to {b:.4g})"), fontsize=9, fontweight="normal")
        ax.margins(x=0.12)
        ax.grid(axis="y", visible=False)
    return fig
