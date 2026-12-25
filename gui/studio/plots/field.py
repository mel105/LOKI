"""Figures shared by loki_kriging and loki_spatial."""

from __future__ import annotations

import math
from typing import Optional

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .table import Table


def variogram(name: str, t: Table, distance: Optional[str]) -> Figure:
    """Variogram; without a name of the distance it is a time in days."""
    size = 1.0
    if distance is None:
        unit, size = series.lag_unit(float(t["lag"].max()))
        distance = f"Distance in time [{unit}]"
    lag, gamma, pairs = t["lag"] / size, t["gamma"], t["pairs"]
    sill, reach = t.scalar("sill"), t.scalar("range") / size
    fig = style.figure(f"Variogram: {name}",
                       f"Model {t.label('model')}, nugget {t.scalar('nugget'):.3g}, sill "
                       f"{sill:.3g}, range {reach:.4g}", 4.6)
    ax = fig.subplots()
    area = 20 + 120 * pairs / max(pairs.max(), 1)
    ax.axhline(sill, color=style.INK_SOFT, lw=1.1, ls=(0, (4, 3)))
    ax.plot(t["model_lag"] / size, t["model_gamma"], color=style.ORANGE, lw=2.2, label="model")
    ax.scatter(lag, gamma, s=area, color=style.BLUE, edgecolor="white", linewidth=0.8, zorder=3,
               label="data (bigger = more pairs)")
    ax.set_ylim(0, 1.12 * max(gamma.max(), sill if sill < 3 * gamma.max() else 0))
    ax.set_xlim(left=0)
    ax.set_xlabel(distance)
    ax.set_ylabel("Semivariance (dashed: sill)")
    style.legend_above(ax, 2)
    return fig


def error_summary(error: np.ndarray) -> str:
    e = error[np.isfinite(error)]
    return (f"{len(e):,} values, RMSE {math.sqrt(np.mean(e ** 2)):.3g}, mean error "
            f"{np.mean(e):.3g}")


def error_histogram(ax, error: np.ndarray) -> None:
    e = error[np.isfinite(error)]
    ax.hist(e, bins=min(60, max(8, int(np.sqrt(len(e))))), color=style.BLUE, edgecolor="white",
            linewidth=0.4)
    ax.axvline(0, color=style.INK_SOFT, lw=1.1)
    ax.set_title("Distribution of the errors")
    ax.set_xlabel("Error")
    ax.set_ylabel("Number of values")
    ax.grid(axis="x", visible=False)
