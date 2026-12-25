"""
Plots of loki_spatial, one group for each CSV file it writes.

spatial_[dataset]_[variable]_grid.csv:
    map          interpolated field with the measured points
    uncertainty  standard deviation of the field (kriging methods)
spatial_[dataset]_[variable]_variogram.csv:
    variogram    differences of the values by their distance
spatial_[dataset]_[variable]_cv.csv:
    crossval     errors on points left out of the interpolation
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import field, series, style
from .names import series_name, table_kind
from .table import Table, sibling


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("spatial", csv_path)
    kind = table_kind("spatial", csv_path)
    if kind == "_variogram":
        yield "variogram", field.variogram(name, Table(
            csv_path, ("lag", "gamma", "pairs", "model_lag", "model_gamma"), "loki_spatial"),
            "Distance of the points")
    elif kind == "_cv":
        yield "crossval", crossval(name, Table(csv_path, ("x", "y", "error"), "loki_spatial"))
    else:
        t = Table(csv_path, ("x", "y", "value"), "loki_spatial")
        other = sibling(csv_path, "_grid", "_points")
        points = Table(other, ("x", "y", "value"), "loki_spatial") if other else None
        yield "map", surface(name, t, "value", points)
        if "variance" in t and np.isfinite(t["variance"]).any():
            yield "uncertainty", surface(name, t, "std", points)


def _aspect(ax, x: np.ndarray, y: np.ndarray) -> None:
    """Same scale on both axes unless the area is a narrow strip."""
    w, h = np.ptp(x), np.ptp(y)
    if h > 0 and 0.4 < w / h < 2.5:
        ax.set_aspect("equal")


def surface(name: str, t: Table, what: str, points) -> Figure:
    x, y = np.unique(t["x"]), np.unique(t["y"])
    v = np.sqrt(np.maximum(t["variance"], 0)) if what == "std" else t["value"]
    grid = np.full((len(y), len(x)), np.nan)
    grid[np.searchsorted(y, t["y"]), np.searchsorted(x, t["x"])] = v
    n = len(points["x"]) if points is not None else 0
    title = "Spatial interpolation" if what == "value" else "Uncertainty of the interpolation"
    fig = style.figure(f"{title}: {name}",
                       f"Grid {len(x)} \N{MULTIPLICATION SIGN} {len(y)}"
                       + (f", {series.plural(n, 'measured point')}" if n else "")
                       + f", values {np.nanmin(v):.4g} to {np.nanmax(v):.4g}", 7.0)
    ax = fig.subplots()
    lo, hi = float(np.nanmin(v)), float(np.nanmax(v))
    if what == "value" and points is not None:
        lo, hi = min(lo, float(points["value"].min())), max(hi, float(points["value"].max()))
    image = ax.pcolormesh(x, y, grid, cmap=style.SEQUENTIAL, vmin=lo, vmax=hi, shading="nearest",
                          rasterized=True)
    if points is not None:
        # Same colours as the map: a point that stands out does not agree with it.
        ax.scatter(points["x"], points["y"], s=26 if n < 300 else 10,
                   c=points["value"] if what == "value" else style.ORANGE,
                   cmap=style.SEQUENTIAL if what == "value" else None,
                   vmin=lo if what == "value" else None, vmax=hi if what == "value" else None,
                   edgecolor="white", linewidth=0.9, label="measured point")
    ax.set_xlabel("x")
    ax.set_ylabel("y")
    ax.grid(visible=False)
    _aspect(ax, x, y)
    style.colorbar(fig, image, ax, "Value" if what == "value" else "Standard deviation")
    return fig


def crossval(name: str, t: Table) -> Figure:
    x, y, e = t["x"], t["y"], t["error"]
    ok = np.isfinite(e)
    fig = style.figure(f"Cross-validation: {name}", field.error_summary(e), 4.8)
    a, b = fig.subplots(1, 2, width_ratios=(1.5, 1))
    limit = float(np.percentile(np.abs(e[ok]), 98)) or 1.0
    dots = a.scatter(x[ok], y[ok], c=e[ok], cmap=style.DIVERGING, vmin=-limit, vmax=limit, s=46,
                     edgecolor=style.INK_SOFT, linewidth=0.5)
    a.set_title("Error at each point")
    a.set_xlabel("x")
    a.set_ylabel("y")
    _aspect(a, x, y)
    style.colorbar(fig, dots, a, "Error")
    field.error_histogram(b, e)
    return fig
