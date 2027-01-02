"""Plots of the task map of loki_iono: TEC over an area from several stations."""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .table import Table, sibling
from .tropo_combine import maps

PROGRAM = "loki_iono"
KINDS = ("_grid", "_points", "_check")
MAX_MAPS = 9            # more panels in one figure are too small


def figures(csv_path: str, kind: str, name: str) -> Iterator[Tuple[str, Figure]]:
    name = name.replace("map_", "", 1)
    if kind == "_grid":
        t = Table(csv_path, ("mjd_gps", "lat_deg", "lon_deg", "vtec_tecu", "sigma_tecu", "global_tecu"), PROGRAM)
        part = _some_times(t)
        places = _stations(csv_path)
        yield "tec_map", maps(name, part, part["vtec_tecu"], "Vertical TEC", "VTEC [TECU]", places)
        if np.isfinite(part["sigma_tecu"]).any():
            yield "tec_sigma", maps(name, part, part["sigma_tecu"], "Accuracy of the map from kriging", "Sigma [TECU]", places)
        difference = part["vtec_tecu"] - part["global_tecu"]
        if np.isfinite(difference).any():
            yield "global_maps", maps(name, part, difference, "Vertical TEC minus global maps", "Difference [TECU]", places, True)
    elif kind == "_points":
        t = Table(csv_path, ("mjd_gps", "station", "lat_deg", "lon_deg", "vtec_tecu", "used", "without_station_tecu"), PROGRAM)
        yield "map_errors", errors(name, t)
        yield "map_stations", stations(name, t)
    else:
        yield "methods", methods(name, Table(csv_path, ("method", "count", "rms_tecu", "median_tecu"), PROGRAM))


class _Part:
    """Chosen rows of a table."""

    def __init__(self, t: Table, rows: np.ndarray):
        self._table, self._rows = t, rows

    def __getitem__(self, column: str) -> np.ndarray:
        return self._table[column][self._rows]


def _some_times(t: Table) -> _Part:
    """At most MAX_MAPS times with the same step, the first one included."""
    times = np.unique(t["mjd_gps"])
    step = -(-len(times) // MAX_MAPS)
    return _Part(t, np.isin(t["mjd_gps"], times[::step]))


def _stations(csv_path: str):
    """Stations of the same run as (longitudes, latitudes)."""
    other = sibling(csv_path, "_grid", "_points")
    if not other:
        return None
    t = Table(other, ("name_lat_deg", "name_lon_deg"), PROGRAM)
    return t["name_lon_deg"], t["name_lat_deg"]


def _rms(v: np.ndarray) -> float:
    v = v[np.isfinite(v)]
    return float(np.sqrt(np.mean(v * v))) if len(v) else float("nan")


def _rms_by(keys: np.ndarray, order, v: np.ndarray) -> np.ndarray:
    return np.array([_rms(v[keys == k]) for k in order])


def errors(name: str, t: Table) -> Figure:
    """RMS of every map at the signals of stations that were left out."""
    used = t["used"] > 0.5
    mjd = t["mjd_gps"][used]
    ours = (t["without_station_tecu"] - t["vtec_tecu"])[used]
    world = (t["global_tecu"] - t["vtec_tecu"])[used]
    world[~np.isfinite(ours)] = np.nan
    times = np.unique(mjd)
    date = style.mjd_to_date(times)
    has_maps = np.isfinite(world).any()
    summary = f"all stations of one time; RMS {_rms(ours):.2f} TECU"
    if has_maps:
        summary += f", global maps at the same signals {_rms(world):.2f} TECU"
    fig, (ax,) = series.stack(f"Errors of the map at stations that were left out: {name}", summary, 1, 4.2)
    ax.plot(date, _rms_by(mjd, times, ours), "o-", color=style.BLUE, lw=1.6, ms=4, clip_on=False, label="this map")
    if has_maps:
        ax.plot(date, _rms_by(mjd, times, world), "o-", color=style.ORANGE, lw=1.4, ms=4, clip_on=False, label="global maps")
        style.legend_above(ax, 2)
    ax.set_ylim(bottom=0)
    ax.set_ylabel("RMS [TECU]")
    series.finish_time([ax], date)
    return fig


def stations(name: str, t: Table) -> Figure:
    """Errors of the map without a station at its signals, from the north to the south."""
    used = t["used"] > 0.5
    station = np.array(t.text("station"))[used]
    d = (t["without_station_tecu"] - t["vtec_tecu"])[used]
    north = np.argsort(-t["name_lat_deg"])
    names, lat = np.array(t.text("name"))[north], t["name_lat_deg"][north]
    mean = np.array([series.nanmean(d[station == n]) for n in names])
    rms = _rms_by(station, names, d)
    fig = style.figure(f"Map without the station minus the station: {name}",
                       f"{series.plural(len(names), 'station')} from the north to the south; a large mean is an error of the "
                       "bias of the receiver, or the others are too far", 1.8 + 0.34 * len(names))
    axes = fig.subplots(1, 2, sharey=True)
    at = np.arange(len(names))
    for ax, v, color, what in ((axes[0], mean, style.BLUE, "Mean [TECU]"), (axes[1], rms, style.ORANGE, "RMS [TECU]")):
        ax.barh(at, v, 0.6, color=color)
        for y, x in zip(at, v):
            text = "too far" if not np.isfinite(x) else style.minus(f"{x:+.2f}" if ax is axes[0] else f"{x:.2f}")
            x = x if np.isfinite(x) else 0.0
            ax.annotate(text, (x, y), xytext=(-4 if x < 0 else 4, 0), textcoords="offset points", va="center",
                        ha="right" if x < 0 else "left", fontsize=8, color=style.INK_SOFT)
        ax.margins(x=0.15)
        ax.set_xlabel(what)
        ax.grid(axis="y", visible=False)
    axes[0].axvline(0, color=style.INK_SOFT, lw=0.8)
    axes[0].set_yticks(at, [f"{n}, {la:.0f}\N{DEGREE SIGN}" for n, la in zip(names, lat)])
    axes[0].invert_yaxis()
    return fig


def methods(name: str, t: Table) -> Figure:
    what, rms, median = t.text("method"), t["rms_tecu"], t["median_tecu"]
    at = np.arange(len(what))
    world = np.array([w.startswith("global") for w in what])
    ours = np.where(world, np.nan, rms)
    best = what[int(np.nanargmin(ours))]
    fig = style.figure(f"Methods of the map at stations that were left out: {name}",
                       f"{int(t['count'][0])} signals; the smallest error has {best} with {np.nanmin(ours):.2f} TECU",
                       1.9 + 0.36 * len(what))
    ax = fig.subplots()
    ax.barh(at - 0.2, rms, 0.36, color=style.BLUE, label="RMS")
    ax.barh(at + 0.2, median, 0.36, color=style.ORANGE, label="median")
    for y, r, m in zip(at, rms, median):
        for v, shift in ((r, -0.2), (m, 0.2)):
            ax.annotate(f"{v:.2f}", (v, y + shift), xytext=(4, 0), textcoords="offset points", va="center", fontsize=8,
                        color=style.INK_SOFT)
    ax.set_yticks(at, what)
    ax.invert_yaxis()
    ax.set_xlabel("Error [TECU]")
    ax.grid(axis="y", visible=False)
    style.legend_above(ax, 2)
    return fig
