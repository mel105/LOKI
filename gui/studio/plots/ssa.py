"""
Plots of loki_ssa, one group for each CSV file it writes.

[dataset]_[parameter]_ssa.csv:
    overview     original series with the reconstructed groups, noise
    diagnostics  distribution and autocorrelation of the noise
[dataset]_[parameter]_ssa_components.csv:
    components   first components
    variance     share of each component and the group it belongs to
    wcorr        w-correlation: components that belong together
"""

from __future__ import annotations

from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table

FIXED = ("mjd", "original", "trend", "noise")
MAX_LISTED = 30                 # components in the variance chart


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("ssa", csv_path)
    if table_kind("ssa", csv_path) == "_ssa":
        yield from _reconstruction(name, Table(csv_path, FIXED, "loki_ssa"))
        return
    t = Table(csv_path, ("mjd", "eigenvalue", "variance"), "loki_ssa")
    yield "components", components(name, t)
    yield "variance", variance(name, t)
    if "w1" in t:
        yield "wcorr", wcorr(name, t)


def _reconstruction(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    date = style.mjd_to_date(t["mjd"])
    noise = t["noise"]
    groups: List[Tuple[str, np.ndarray]] = [
        (g, t[g]) for g in t.names if g not in ("mjd", "original", "noise")]
    groups = [(g, y) for g, y in groups if np.isfinite(y).any()]
    # The largest group sits at the level of the series, the others around zero.
    groups.sort(key=lambda item: -np.nanmean(item[1] ** 2))
    n_rows = max(1, len(groups)) + 1
    total = np.nanvar(t["original"])
    fig, axes = series.stack(
        f"SSA: {name}", f"{series.span(date)}, {len(date):,} values, noise has "
        f"{100 * np.nanvar(noise) / total:.3g} % of the variance", n_rows, 1.6 + 2.2 * n_rows,
        (1.5,) + (1,) * (n_rows - 1))
    series.raw_line(axes[0], date, t["original"], "original")
    axes[0].set_title("Original series and its main part")
    for k, (g, y) in enumerate(groups):
        series.line(axes[k], date, y, g)
        if k:
            axes[k].set_title(f"Group: {g}")
            series.zero_line(axes[k])
    style.legend_above(axes[0], 2)
    series.line(axes[-1], date, noise, "noise", style.BLUE, 0.6)
    axes[-1].set_title("Noise")
    for ax in axes:
        ax.set_ylabel("Value")
    series.finish_time(axes, date)
    yield "overview", fig
    if np.nanstd(noise) > series.SAME:
        yield "diagnostics", series.diagnostics(name, t["mjd"], noise, "Noise")


def components(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd"])
    share = 100 * t["variance"]
    parts = t.numbered("F")
    n_rows = (len(parts) + 1) // 2
    fig = style.figure(f"SSA components: {name}",
                       f"First {len(parts)} of {len(share)}, window {t.scalar('window'):.0f} "
                       "samples. Pairs of similar waves form one oscillation",
                       1.0 + 1.7 * n_rows)
    axes = fig.subplots(n_rows, 2, sharex=True, squeeze=False)
    for k, ax in enumerate(axes.ravel()):
        if k >= len(parts):
            ax.set_visible(False)
            continue
        series.line(ax, date, parts[k], "", style.BLUE, 0.9)
        ax.set_title(f"{k + 1}   ({share[k]:.2g} %)")
        ax.grid(axis="x", visible=False)
        ax.set_xlim(date[0], date[-1])
    for ax in axes[-1]:
        style.date_axis(ax)
    return fig


def variance(name: str, t: Table) -> Figure:
    share = 100 * t["variance"]
    n = min(MAX_LISTED, len(share))
    group = (t.text("group") if "group" in t else []) + [""] * len(share)
    names = list(dict.fromkeys(g or "not grouped" for g in group[:n]))
    fig = style.figure(f"SSA variance: {name}",
                       f"First {n} components hold {share[:n].sum():.4g} % of the total", 4.2)
    a, b = fig.subplots(1, 2, width_ratios=(1.6, 1))
    k = np.arange(1, n + 1)
    for i, g in enumerate(names):
        mine = np.array([(x or "not grouped") == g for x in group[:n]])
        a.bar(k[mine], share[:n][mine], width=0.72,
              color=style.CATEGORICAL[i % len(style.CATEGORICAL)], label=g)
    a.set_yscale("log")
    a.set_title("Share of each component")
    a.set_ylabel("Variance [%], log scale")
    style.legend_above(a, max(1, min(4, len(names))))
    b.plot(k, np.cumsum(share[:n]), color=style.BLUE, lw=2, marker="o", ms=4)
    b.set_title("Cumulative share")
    b.set_ylabel("Variance [%]")
    for ax in (a, b):
        ax.set_xlabel("Component")
        ax.set_xlim(0.3, n + 0.7)
        ax.grid(axis="x", visible=False)
    return fig


def wcorr(name: str, t: Table) -> Figure:
    w = np.abs(np.column_stack(t.numbered("w")))
    n = len(w)
    fig = style.figure(f"SSA w-correlation: {name}",
                       "Dark cells off the diagonal: these components belong together", 6.6)
    ax = fig.subplots()
    labels = [str(i + 1) if n <= 15 or (i + 1) % 5 == 0 or i == 0 else "" for i in range(n)]
    image = style.heatmap(ax, w, labels, labels, style.SEQUENTIAL, 0, 1)
    ax.set_xlabel("Component")
    ax.set_ylabel("Component")
    style.colorbar(fig, image, ax, "|w-correlation|")
    return fig
