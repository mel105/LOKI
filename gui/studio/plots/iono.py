"""
Plots of loki_iono (iono_[station]_[table].csv).

vertical:
    vtec            vertical TEC over the station against global maps, its change to the north and east
signals:
    signals         vertical TEC where every signal crosses the ionosphere, differences from the maps
    pierce_points   the same on a map, by parts of the day
    roti            disturbances of the ionosphere (only when they could be computed)

Task map (TEC over an area, see iono_map.py):
grid:
    tec_map         vertical TEC at the times of the maps, dots are the stations
    tec_sigma       its accuracy from kriging
    global_maps     the map minus global maps
points:
    map_errors      errors in time at stations that were left out
    map_stations    errors of every station
check:
    methods         errors of all methods
"""

from __future__ import annotations

import math
from typing import Iterator, Tuple

import numpy as np
from matplotlib.collections import LineCollection
from matplotlib.dates import date2num
from matplotlib.figure import Figure

from . import iono_map, series, style
from .gnss import _broken
from .names import series_name, table_kind
from .table import Table

PROGRAM = "loki_iono"
MAX_PANELS = 6


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("iono", csv_path)
    if table_kind("iono", csv_path) in iono_map.KINDS:
        yield from iono_map.figures(csv_path, table_kind("iono", csv_path), name)
        return
    if table_kind("iono", csv_path) == "_vertical":
        yield "vtec", vtec(name, Table(csv_path, ("mjd_gps", "vtec_tecu", "north_tecu_deg", "map_tecu"), PROGRAM))
        return
    t = Table(csv_path, ("satellite", "part", "mjd_gps", "vtec_tecu", "pierce_lat_deg", "map_tecu", "roti_tecu_min"),
              PROGRAM)
    yield "signals", signals(name, t)
    yield "pierce_points", pierce_points(name, t)
    if np.isfinite(t["roti_tecu_min"]).any():
        yield "roti", roti(name, t)


def _rms(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.sqrt(np.mean(v * v))) if len(v) else math.nan


def vtec(name: str, t: Table) -> Figure:
    v, maps = t["vtec_tecu"], t["map_tecu"]
    date, (y, m, north, east) = _broken(t["mjd_gps"], v, maps, t["north_tecu_deg"], t["east_tecu_deg"])
    has_maps = np.isfinite(maps).any()
    summary = f"{series.span(date)} GPS time, from {np.nanmin(v):.1f} to {np.nanmax(v):.1f} TECU"
    if has_maps:
        summary += f"; station minus maps: mean {style.signed(series.nanmean(v - maps), 2)}, RMS {_rms(v - maps):.2f} TECU"
    fig, axes = series.stack(f"Vertical TEC over the station: {name}", summary, 2, 6.4, (1.7, 1))
    axes[0].plot(date, y, "o-", color=style.BLUE, lw=1.6, ms=3.5, label="LOKI, from the station")
    if has_maps:
        axes[0].plot(date, m, color=style.ORANGE, lw=1.4, label="Global maps (IONEX)")
        style.legend_above(axes[0], 2)
    axes[0].set_ylim(bottom=min(0.0, float(np.nanmin(v))))
    axes[0].set_ylabel("VTEC [TECU]")
    series.zero_line(axes[1])
    axes[1].plot(date, north, color=style.BLUE, lw=1.4, label="To the north")
    axes[1].plot(date, east, color=style.ORANGE, lw=1.4, label="To the east")
    axes[1].set_ylabel("Change [TECU/deg]")
    style.legend_above(axes[1], 2)
    series.finish_time(axes, date)
    return fig


def _tracks(ax, x: np.ndarray, y: np.ndarray, value: np.ndarray, part: np.ndarray, cmap, low: float, high: float):
    """Lines of satellites coloured by a value."""
    points = np.column_stack([x, y])
    same = part[1:] == part[:-1]
    lines = LineCollection(np.stack([points[:-1][same], points[1:][same]], axis=1), cmap=cmap, lw=1.3)
    lines.set_array(0.5 * (value[1:] + value[:-1])[same])
    lines.set_clim(low, high)
    ax.add_collection(lines)
    return lines


def signals(name: str, t: Table) -> Figure:
    v, maps, part = t["vtec_tecu"], t["map_tecu"], t["part"]
    date = style.mjd_to_date(t["mjd_gps"])
    days = date2num(date)
    north = t["pierce_lat_deg"] - t.scalar("station_lat_deg")
    has_maps = np.isfinite(maps).any()
    summary = f"{len(set(t.text('satellite')))} satellites, {series.plural(len(set(part)), 'part')} without an interruption"
    if has_maps:
        summary += f"; signals minus maps: mean {style.signed(series.nanmean(v - maps), 2)}, RMS {_rms(v - maps):.2f} TECU"
    fig, axes = series.stack(f"Vertical TEC on the signals: {name}", summary, 1 + has_maps, 4.4 + 2.4 * has_maps,
                             (1.7, 1) if has_maps else None)
    top = max(float(np.max(np.abs(north))), 1.0)
    lines = _tracks(axes[0], days, v, north, part, style.DIVERGING, -top, top)
    axes[0].set_ylim(min(0.0, float(v.min())), 1.05 * float(v.max()))
    axes[0].set_ylabel("VTEC [TECU]")
    if has_maps:
        series.zero_line(axes[1])
        d = v - maps
        _tracks(axes[1], days, d, north, part, style.DIVERGING, -top, top)
        limit = 1.1 * max(1.0, float(np.nanmax(np.abs(d))))
        axes[1].set_ylim(-limit, limit)
        axes[1].set_ylabel("Minus maps [TECU]")
    order = np.sort(date)
    series.finish_time(axes, order)
    style.colorbar(fig, lines, list(axes), "North of the station [deg]")
    return fig


def pierce_points(name: str, t: Table) -> Figure:
    mjd, v, part = t["mjd_gps"], t["vtec_tecu"], t["part"]
    lat, lon = t["pierce_lat_deg"], t["pierce_lon_deg"]
    station = t.scalar("station_lat_deg"), t.scalar("station_lon_deg")
    lon = station[1] + (lon - station[1] + 180.0) % 360.0 - 180.0         # no jump at 180 deg
    first, last = math.floor(mjd.min() * 24.0 + 1e-6), math.ceil(mjd.max() * 24.0 - 1e-6)
    step = max(1, math.ceil((last - first) / MAX_PANELS))
    edges = np.arange(first, last, step)
    columns = min(3, len(edges))
    rows = math.ceil(len(edges) / columns)
    shape = np.ptp(lat) / (np.ptp(lon) * math.cos(math.radians(station[0])))
    panel = min((style.WIDTH_IN - 2.0) / columns * shape, 4.5)
    fig = style.figure(f"Where the signals cross the ionosphere: {name}",
                       f"Vertical TEC from {v.min():.1f} to {v.max():.1f} TECU; the cross is the station",
                       1.5 + rows * (panel + 0.45))
    axes = fig.subplots(rows, columns, sharex=True, sharey=True, squeeze=False)
    low, high = float(np.percentile(v, 1)), float(np.percentile(v, 99))
    lines = None
    for k, ax in enumerate(axes.flat):
        if k >= len(edges):
            ax.set_visible(False)
            continue
        here = (mjd * 24.0 >= edges[k]) & (mjd * 24.0 < edges[k] + step)
        lines = _tracks(ax, lon[here], lat[here], v[here], part[here], style.SEQUENTIAL, low, high)
        ax.plot(station[1], station[0], "+", color=style.INK, ms=9, mew=1.5)
        ax.set_xlim(lon.min() - 1, lon.max() + 1)
        ax.set_ylim(lat.min() - 1, lat.max() + 1)
        ax.set_aspect(1.0 / math.cos(math.radians(station[0])))
        a, b = style.mjd_to_date(np.array([edges[k] / 24.0, min(edges[k] + step, last) / 24.0]) + 1e-9)
        ax.set_title(f"{str(a.astype('datetime64[m]')).replace('T', ' ')} to {str(b.astype('datetime64[m]'))[11:]}")
        if k % columns == 0:
            ax.set_ylabel("Latitude [deg]")
        if k + columns >= len(edges):
            ax.set_xlabel("Longitude [deg]")
            ax.tick_params(labelbottom=True)
    style.colorbar(fig, lines, list(axes.flat), "VTEC [TECU]")
    return fig


def roti(name: str, t: Table) -> Figure:
    r, limit = t["roti_tecu_min"], t.scalar("roti_limit")
    north = t["pierce_lat_deg"] - t.scalar("station_lat_deg")
    ok = np.isfinite(r)
    date = style.mjd_to_date(t["mjd_gps"])
    over = ok & (r > limit)
    fig, (ax,) = series.stack(
        f"Disturbances of the ionosphere: {name}",
        f"scatter of the rate of TEC (ROTI); {over.sum()} of {series.plural(int(ok.sum()), 'value')} over the limit "
        f"{limit:g} TECU/min", 1, 4.4)
    top = max(float(np.max(np.abs(north))), 1.0)
    order = np.argsort(r[ok])
    dots = ax.scatter(date[ok][order], r[ok][order], c=north[ok][order], cmap=style.DIVERGING, vmin=-top, vmax=top, s=9, lw=0)
    ax.axhline(limit, color=style.INK, lw=1.0, ls="--")
    ax.annotate("limit", (1, limit), xycoords=("axes fraction", "data"), xytext=(-4, 3), textcoords="offset points",
                ha="right", color=style.INK, fontsize=9)
    ax.set_ylim(0, 1.1 * max(limit, float(r[ok].max())))
    ax.set_ylabel("ROTI [TECU/min]")
    series.finish_time([ax], np.sort(date))
    style.colorbar(fig, dots, [ax], "North of the station [deg]")
    return fig
