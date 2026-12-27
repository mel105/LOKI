"""
Plots of loki_geodesy.

geodesy_[dataset]_distances.csv, task "inverse":
    distances    length and azimuth of the lines between the points
    accuracy     standard deviations of the lengths and azimuths, if they are known
geodesy_[dataset]_direct.csv, task "direct":
    end_points   map of the lines with the enlarged error ellipses of their ends
geodesy_[dataset]_line_points.csv and _lines.csv, task "line":
    line_map     geodesics and loxodromes in latitude and longitude
    line_lengths how much longer the loxodromes are
geodesy_[dataset]_polygon.csv, task "polygon":
    polygon      the polygon with its area on the ellipsoid and on the map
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
WIDE_MAP = 60               # degrees; a larger map has the same scale for both axes


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("geodesy", csv_path)
    kind = table_kind("geodesy", csv_path)
    if kind == "_line_points":
        yield "line_map", line_map(name, Table(
            csv_path, ("pair", "geodesic_lat_deg", "geodesic_lon_deg", "loxodrome_lat_deg",
                       "loxodrome_lon_deg"), "loki_geodesy"))
        return
    if kind == "_lines":
        yield "line_lengths", line_lengths(name, Table(
            csv_path, ("pair", "geodesic_m", "loxodrome_m"), "loki_geodesy"))
        return
    if kind == "_polygon":
        yield "polygon", polygon(name, Table(
            csv_path, ("vertex", "lat_deg", "lon_deg", "area_m2", "perimeter_m"), "loki_geodesy"))
        return
    if kind == "_direct":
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
    _map_axes(ax, lat)
    if "ellipse_a_m" in t and n <= 200:
        title = error_ellipses(ax, t, lon[1], lat[1], True,
                               max(np.ptp(lon) * kx, np.ptp(lat) * ky), share=0.15)
        if title:
            ax.set_title(title[0].upper() + title[1:], fontsize=10)
    fig.legend(loc="outside lower center", ncols=2)
    return fig


def _map_axes(ax, lat: np.ndarray) -> None:
    """Longitude and latitude in the ratio of their lengths, north at the top."""
    kx, ky = metres_per_unit(lat, True)
    wide = np.ptp(lat) > WIDE_MAP
    ax.set_aspect(1.0 if wide else ky / kx, adjustable="datalim")
    for axis in (ax.xaxis, ax.yaxis):
        axis.get_major_formatter().set_useOffset(False)
    if wide:
        ax.set_xticks(range(-180, 181, 60))
        ax.set_yticks(range(-90, 91, 30))
    else:
        ax.locator_params(nbins=6)
    ax.set_xlabel(f"Longitude [{DEG}]")
    ax.set_ylabel(f"Latitude [{DEG}]")


def _cut_at_date_line(lon: np.ndarray, lat: np.ndarray) -> Tuple[np.ndarray, np.ndarray]:
    """Longitudes from -180 to 180 with a gap where the line crosses 180 degrees."""
    jump = np.flatnonzero(np.abs(np.diff(lon)) > 180) + 1
    return np.insert(lon, jump, np.nan), np.insert(lat, jump, np.nan)


def line_map(name: str, t: Table) -> Figure:
    pairs = np.unique(t["pair"])
    fig = style.figure(f"Geodesic and loxodrome: {name}",
                       f"{series.plural(len(pairs), 'line')}, method {t.label('method')}", 6.0)
    ax = fig.subplots()
    for kind, label, color in (("geodesic", "geodesic, the shortest line", style.BLUE),
                               ("loxodrome", "loxodrome, constant azimuth", style.ORANGE)):
        lat, lon = t[f"{kind}_lat_deg"], t[f"{kind}_lon_deg"]
        for p in pairs:
            mine = t["pair"] == p
            ax.plot(*_cut_at_date_line(lon[mine], lat[mine]), color=color, lw=1.8,
                    label=label if p == pairs[0] else None)
    lat, lon = t["geodesic_lat_deg"], t["geodesic_lon_deg"]
    first = np.flatnonzero(np.diff(t["pair"], prepend=np.nan) != 0)
    ends = np.append(first, len(lat) - 1)
    ax.plot(lon[ends], lat[ends], ls="none", marker="o", ms=5, mfc="white", mec=style.INK, mew=1.2,
            zorder=3)
    if len(ends) <= MAX_LABELS:
        drawn = set()
        for k, e in enumerate(ends, 1):
            place = (round(lon[e], 6), round(lat[e], 6))
            if place not in drawn:                          # a closed route ends where it starts
                ax.annotate(f"{k}", (lon[e], lat[e]), xytext=(7, 6), textcoords="offset points",
                            fontsize=9)
            drawn.add(place)
    ax.margins(0.08)
    _map_axes(ax, lat)
    fig.legend(loc="outside lower center", ncols=2)
    return fig


def line_lengths(name: str, t: Table) -> Figure:
    g, x = t["geodesic_m"], t["loxodrome_m"]
    n = len(g)
    longer = np.where(g > 0, 100 * (x / np.where(g > 0, g, 1) - 1), 0.0)
    fig = style.figure(f"Length of the loxodromes: {name}",
                       f"{series.plural(n, 'line')}, compared with the geodesics, method "
                       f"{t.label('method')}", 1.6 + 0.45 * n if 5 <= n <= MAX_LABELS else 3.6)
    ax = fig.subplots()
    if n <= MAX_LABELS:
        bars = ax.barh([f"Line {p:.0f}" for p in t["pair"]], longer, height=0.6, color=style.BLUE)
        ax.bar_label(bars, [f"{v:.3g} %: {b / 1000:,.3f} km instead of {a / 1000:,.3f} km"
                            for v, a, b in zip(longer, g, x)], padding=5)
        ax.invert_yaxis()
        ax.set_xlim(0, 1.8 * max(longer.max(), 1e-9))
        ax.grid(axis="y", visible=False)
        ax.set_xlabel("Loxodrome longer by [%]")
    else:
        ax.vlines(t["pair"], 0, longer, color=style.BLUE, lw=1)
        ax.set_ylim(bottom=0)
        ax.set_xlabel("Line")
        ax.set_ylabel("Loxodrome longer by [%]")
    return fig


def _area(m2: float) -> str:
    if m2 >= 1e7:
        return f"{m2 / 1e6:,.4f} km\N{SUPERSCRIPT TWO}"
    if m2 >= 1e4:
        return f"{m2 / 1e4:,.4f} ha"
    return f"{m2:,.2f} m\N{SUPERSCRIPT TWO}"


def polygon(name: str, t: Table) -> Figure:
    lat, lon = t["lat_deg"], np.unwrap(t["lon_deg"], period=360)
    n = len(lat)
    area = t.scalar("area_m2")
    text = [f"Area on the ellipsoid {_area(area)}"]
    if "sigma_area_m2" in t:
        text[0] += f", standard deviation {t.scalar('sigma_area_m2'):,.3g} m\N{SUPERSCRIPT TWO}"
    if "plane_area_m2" in t:
        plane = t.scalar("plane_area_m2")
        text.append(style.minus(f"Area in {t.label('plane')} {_area(plane)}, difference "
                                f"{plane - area:,.4g} m\N{SUPERSCRIPT TWO} "
                                f"({1e6 * (plane / area - 1):,.1f} ppm)" if area > 0 else ""))
    fig = style.figure(f"Polygon: {name}", f"{n} vertices, perimeter "
                       f"{t.scalar('perimeter_m'):,.3f} m", 6.0)
    ax = fig.subplots()
    ax.fill(lon, lat, facecolor=style.RAW, alpha=0.35, edgecolor="none")
    ax.plot(np.append(lon, lon[0]), np.append(lat, lat[0]), color=style.BLUE, lw=1.8,
            marker="o", ms=5 if n < 200 else 0, mfc=style.BLUE, mec="white", mew=0.6)
    if n <= MAX_LABELS:
        for p, x, y in zip(t["vertex"], lon, lat):
            ax.annotate(f"{p:.0f}", (x, y), xytext=(7, 6), textcoords="offset points", fontsize=9)
    ax.margins(0.1)
    _map_axes(ax, lat)
    ax.set_title("\n".join(text), fontsize=10)
    return fig
