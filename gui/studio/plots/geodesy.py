"""
Plots of loki_geodesy.

geodesy_[dataset]_distances.csv, task "inverse":
    distances    length and azimuth of the lines between the points
    accuracy     standard deviations of the lengths and azimuths, if they are known
geodesy_[dataset]_direct.csv, task "direct":
    end_points   map of the lines with the enlarged error ellipses of their ends
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .ellipses import error_ellipses, length_unit, metres_per_unit
from .names import series_name, table_kind
from .table import Table

DEG = "\N{DEGREE SIGN}"
SIDES = ("N", "NE", "E", "SE", "S", "SW", "W", "NW")
MAX_LABELS = 25


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("geodesy", csv_path)
    if table_kind("geodesy", csv_path) == "_direct":
        yield "end_points", end_points(name, Table(
            csv_path, ("point", "start_lat_deg", "start_lon_deg", "end_lat_deg", "end_lon_deg",
                       "distance_m"), "loki_geodesy"))
        return
    t = Table(csv_path, ("pair", "distance_m", "azimuth_fwd_deg"), "loki_geodesy")
    yield "distances", distances(name, t)
    if "sigma_distance_m" in t and np.isfinite(t["sigma_distance_m"]).any():
        yield "accuracy", accuracy(name, t)


def distances(name: str, t: Table) -> Figure:
    d, az = t["distance_m"], t["azimuth_fwd_deg"]
    n = len(d)
    km = d.max() >= 5000
    d = d / 1000 if km else d
    fig = style.figure(f"Distances: {name}",
                       f"{series.plural(n, 'line')}, method {t.label('method')}, total "
                       f"{d.sum():,.3f} {'km' if km else 'm'}",
                       1.6 + 0.38 * n if 5 <= n <= 30 else (3.4 if n < 5 else 5.0))
    ax = fig.subplots()
    if n <= 30:
        names = [f"Line {p:.0f}" for p in t["pair"]]
        bars = ax.barh(names, d, height=0.6, color=style.BLUE)
        labels = [f"{v:,.3f}, azimuth {a:.1f}{DEG} ({SIDES[int((a + 22.5) // 45) % 8]})"
                  for v, a in zip(d, az)]
        ax.bar_label(bars, labels, padding=5)
        ax.invert_yaxis()
        ax.set_xlim(0, 1.45 * d.max())
        ax.grid(axis="y", visible=False)
        ax.set_xlabel(f"Distance [{'km' if km else 'm'}]")
    else:
        ax.vlines(t["pair"], 0, d, color=style.BLUE, lw=1)
        ax.set_ylim(bottom=0)
        ax.set_xlabel("Line")
        ax.set_ylabel(f"Distance [{'km' if km else 'm'}]")
    return fig


def accuracy(name: str, t: Table) -> Figure:
    """Standard deviations of the lines; lines between identical points have none."""
    n = len(t["pair"])
    unit, label = length_unit(float(np.nanmax(t["sigma_distance_m"])))
    fig = style.figure(f"Accuracy of the lines: {name}",
                       f"Standard deviation, {series.plural(n, 'line')}, method "
                       f"{t.label('method')}", 4.0)
    panels = ((t["sigma_distance_m"] / unit, "Distance", label),
              (t["sigma_azimuth_fwd_arcsec"], "Azimuth at the first point", "arcsec"))
    for ax, (v, title, u) in zip(fig.subplots(1, 2), panels):
        if n <= MAX_LABELS:
            ax.bar(t["pair"], v, width=0.65, color=style.BLUE)
            ax.set_xticks(t["pair"], [f"{p:.0f}" for p in t["pair"]])
        else:
            ax.plot(t["pair"], v, ls="none", marker="o", ms=3, color=style.BLUE)
        ax.set_ylim(bottom=0)
        ax.set_xlim(0.4, max(n, 2) + 0.6)
        ax.set_title(title)
        ax.set_xlabel("Line")
        ax.set_ylabel(f"Standard deviation [{u}]")
        ax.grid(axis="x", visible=False)
    return fig


def end_points(name: str, t: Table) -> Figure:
    """Lines from the known points to the computed ones, north at the top."""
    lat = np.array([t["start_lat_deg"], t["end_lat_deg"]])
    lon = np.unwrap([t["start_lon_deg"], t["end_lon_deg"]], period=360, axis=0)
    n = lat.shape[1]
    fig = style.figure(f"End points: {name}",
                       f"{series.plural(n, 'line')}, method {t.label('method')}, longest "
                       f"{t['distance_m'].max():,.3f} m", 6.0)
    ax = fig.subplots()
    ax.plot(lon, lat, color=style.RAW, lw=1.4, zorder=1)
    size = 4 if n < 200 else 3
    for k, (label, face) in enumerate((("known point", "white"), ("computed point", style.BLUE))):
        ax.plot(lon[k], lat[k], ls="none", marker="o", ms=size, mfc=face, mec=style.BLUE, mew=1.2,
                label=label, zorder=3)
    if n <= MAX_LABELS:
        for p, x, y in zip(t["point"], lon[1], lat[1]):
            ax.annotate(f"{p:.0f}", (x, y), xytext=(7, 6), textcoords="offset points", fontsize=9)
    ax.margins(0.12)
    kx, ky = metres_per_unit(lat, True)
    ax.set_aspect(ky / kx, adjustable="datalim")
    if "ellipse_a_m" in t and n <= 200:
        title = error_ellipses(ax, t, lon[1], lat[1], True,
                               max(np.ptp(lon) * kx, np.ptp(lat) * ky), share=0.15)
        if title:
            ax.set_title(title[0].upper() + title[1:], fontsize=10)
    for axis in (ax.xaxis, ax.yaxis):
        axis.get_major_formatter().set_useOffset(False)
    ax.locator_params(nbins=6)
    ax.set_xlabel(f"Longitude [{DEG}]")
    ax.set_ylabel(f"Latitude [{DEG}]")
    fig.legend(loc="outside lower center", ncols=2)
    return fig
