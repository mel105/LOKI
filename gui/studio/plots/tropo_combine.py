"""Plots of the task combine of loki_tropo: GNSS and the weather model over an area."""

from __future__ import annotations

import math
from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .table import Table, sibling

PROGRAM = "loki_tropo"
KINDS = ("_map", "_stations", "_times", "_check", "_points")
KG_M2 = "kg/m\N{SUPERSCRIPT TWO}"
MAX_POINTS = 6          # more lines in one figure cannot be read


def figures(csv_path: str, kind: str, name: str) -> Iterator[Tuple[str, Figure]]:
    name = name.replace("combine_", "", 1)
    if kind == "_map":
        t = Table(csv_path, ("mjd_gps", "lat_deg", "lon_deg", "ztd_mm", "zwd_mm", "model_zwd_mm", "iwv_kg_m2"), PROGRAM)
        places = _stations(csv_path)
        yield "ztd_map", maps(name, t, t["ztd_mm"], "Total zenith delay", "ZTD [mm]", places)
        yield "zwd_map", maps(name, t, t["zwd_mm"], "Wet zenith delay", "ZWD [mm]", places)
        yield "iwv_map", maps(name, t, t["iwv_kg_m2"], "Water vapour", f"IWV [{KG_M2}]", places)
        yield "gnss_effect", maps(name, t, t["zwd_mm"] - t["model_zwd_mm"], "Wet delay, combination minus ERA5",
                                  "Difference [mm]", places, True)
    elif kind == "_stations":
        yield "stations", stations(name, Table(csv_path, ("lat_deg", "lon_deg", "mean_mm", "model_mean_mm"), PROGRAM))
    elif kind == "_times":
        yield "errors", errors(name, Table(csv_path, ("mjd_gps", "std_mm", "model_std_mm"), PROGRAM))
    elif kind == "_check":
        yield "variants", variants(name, Table(csv_path, ("left_out", "variant", "std_mm", "mean_mm"), PROGRAM))
    else:
        yield "points", points(name, Table(csv_path, ("name", "mjd_gps", "ztd_mm", "iwv_kg_m2"), PROGRAM))


def _stations(csv_path: str):
    """Used stations of the same run as (longitudes, latitudes)."""
    other = sibling(csv_path, "_map", "_stations")
    if not other:
        return None
    t = Table(other, ("lat_deg", "lon_deg", "used"), PROGRAM)
    used = t["used"] > 0.5
    return t["lon_deg"][used], t["lat_deg"][used]


def _map_axes(ax, lat: np.ndarray) -> None:
    """One kilometre has the same length in both directions in the middle of the map."""
    ax.set_aspect(1.0 / math.cos(math.radians(float(np.mean(lat)))))
    ax.grid(visible=False)


def maps(name: str, t: Table, values: np.ndarray, what: str, unit: str, places, around_zero: bool = False) -> Figure:
    lat, lon = np.unique(t["lat_deg"]), np.unique(t["lon_deg"])
    times = np.unique(t["mjd_gps"])
    columns = min(len(times), 2 if len(times) <= 4 else 3)
    rows = math.ceil(len(times) / columns)
    shape = np.ptp(lat) / (np.ptp(lon) * math.cos(math.radians(float(np.mean(lat)))))
    panel = (style.WIDTH_IN - 2.0) / columns * shape
    fig = style.figure(f"{what}: {name}",
                       f"{series.plural(len(times), 'time')}, from {np.nanmin(values):.1f} to {np.nanmax(values):.1f}, mean "
                       f"{style.signed(float(np.nanmean(values)), 1) if around_zero else format(np.nanmean(values), '.1f')}; "
                       "dots are the GNSS stations", 1.5 + rows * (panel + 0.45))
    axes = fig.subplots(rows, columns, sharex=True, sharey=True, squeeze=False)
    low, high = float(np.nanmin(values)), float(np.nanmax(values))
    if around_zero:
        high = max(float(np.nanpercentile(np.abs(values), 99)), 1.0)
        low = -high
    image = None
    for k, ax in enumerate(axes.flat):
        if k >= len(times):
            ax.set_visible(False)
            continue
        here = t["mjd_gps"] == times[k]
        grid = np.full((len(lat), len(lon)), np.nan)
        grid[np.searchsorted(lat, t["lat_deg"][here]), np.searchsorted(lon, t["lon_deg"][here])] = values[here]
        image = ax.pcolormesh(lon, lat, grid, cmap=style.DIVERGING if around_zero else style.SEQUENTIAL, vmin=low,
                              vmax=high, shading="nearest", rasterized=True)
        if places is not None:
            ax.plot(*places, "o", color=style.INK, ms=3.0, mew=0.5, mec="white")
            ax.set_xlim(lon[0], lon[-1])
            ax.set_ylim(lat[0], lat[-1])
        ax.set_title(str(style.mjd_to_date(times[k:k + 1])[0].astype("datetime64[m]")).replace("T", " ") + " GPS time")
        _map_axes(ax, lat)
    for ax in axes[:, 0]:
        ax.set_ylabel("Latitude [deg]")
    for k in range(columns):
        # The lowest panel of a column that is drawn
        ax = axes[max(r for r in range(rows) if r * columns + k < len(times)), k]
        ax.set_xlabel("Longitude [deg]")
        ax.tick_params(labelbottom=True)
    style.colorbar(fig, image, list(axes.flat), unit)
    return fig


def stations(name: str, t: Table) -> Figure:
    used = t["used"] > 0.5
    ours, model = t["mean_mm"], t["model_mean_mm"]
    letter = t.text("variant")[0]
    fig = style.figure(
        f"Zenith delay minus GNSS at stations that were left out: {name}",
        f"{series.plural(int(used.sum()), 'station')}, means of the day; typical error (median) "
        f"{np.nanmedian(np.abs(ours[used])):.1f} mm with GNSS around, {np.nanmedian(np.abs(model[used])):.1f} mm for ERA5 alone"
        + (f"; crosses: {series.plural(int((~used).sum()), 'station')} not used" if (~used).any() else ""), 4.6)
    axes = fig.subplots(1, 2, sharex=True, sharey=True)
    top = max(float(np.nanpercentile(np.abs(np.concatenate([ours[used], model[used]])), 98)), 1.0)
    dots = None
    for ax, v, what in zip(axes, (ours, model), (f"Combination, variant {letter}", "ERA5 alone")):
        dots = ax.scatter(t["lon_deg"][used], t["lat_deg"][used], c=v[used], cmap=style.DIVERGING, vmin=-top, vmax=top, s=60,
                          edgecolor=style.INK_SOFT, linewidth=0.5)
        ax.plot(t["lon_deg"][~used], t["lat_deg"][~used], "x", color=style.INK, ms=6)
        ax.set_title(what)
        ax.set_xlabel("Longitude [deg]")
        _map_axes(ax, t["lat_deg"])
    axes[0].set_ylabel("Latitude [deg]")
    style.colorbar(fig, dots, list(axes), "Mean difference [mm]")
    return fig


def errors(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd_gps"])
    ours, model = t["std_mm"], t["model_std_mm"]
    fig, axes = series.stack(
        f"Errors at stations that were left out: {name}",
        f"all stations of one time; standard deviation on average {np.nanmean(ours):.1f} mm, ERA5 alone {np.nanmean(model):.1f} mm",
        2, 6.0)
    for ax, a, b, what in ((axes[0], ours, model, "Standard deviation [mm]"),
                           (axes[1], t["mean_mm"], t["model_mean_mm"], "Mean [mm]")):
        ax.plot(date, a, "o-", color=style.BLUE, lw=1.4, ms=4, clip_on=False, label=f"combination, variant {t.text('variant')[0]}")
        ax.plot(date, b, "o-", color=style.ORANGE, lw=1.0, ms=4, clip_on=False, label="ERA5 alone")
        ax.set_ylabel(what)
    axes[0].set_ylim(bottom=0)
    series.zero_line(axes[1])
    style.legend_above(axes[0], 2)
    series.finish_time(axes, date)
    return fig


def variants(name: str, t: Table) -> Figure:
    groups: List[str] = list(dict.fromkeys(t.text("left_out")))
    letters: List[str] = list(dict.fromkeys(t.text("variant")))
    described: Dict[str, str] = dict(zip(t.text("variant"), t.text("description")))
    rms = {(g, v): x for g, v, x in zip(t.text("left_out"), t.text("variant"), t["rms_mm"])}
    first = min(letters, key=lambda v: rms[groups[0], v])
    fig = style.figure(f"Variants of the combination: {name}",
                       f"error of the zenith delay (RMS) at places that were left out; the best without one place is {first} "
                       f"with {rms[groups[0], first]:.1f} mm", 4.8)
    ax = fig.subplots()
    width = 0.8 / len(groups)
    for k, group in enumerate(groups):
        at = np.arange(len(letters)) + (k - (len(groups) - 1) / 2) * width
        heights = [rms[group, v] for v in letters]
        ax.bar(at, heights, 0.92 * width, color=style.CATEGORICAL[k], label=f"{group} left out")
        for x, h in zip(at, heights):
            ax.text(x, h, f"{h:.1f}", ha="center", va="bottom", fontsize=8, color=style.INK_SOFT)
    ax.set_xticks(range(len(letters)), [f"{v}\n" + described[v].replace(", ", ",\n").replace(" from ", "\nfrom ").replace(
        " + ", " +\n").replace("the ", "the\n") for v in letters])
    ax.set_ylabel("RMS [mm]")
    ax.grid(axis="x", visible=False)
    style.legend_above(ax, len(groups))
    return fig


def points(name: str, t: Table) -> Figure:
    names = list(dict.fromkeys(t.text("name")))
    shown = names[:MAX_POINTS]
    label = np.array(t.text("name"))
    fig, axes = series.stack(
        f"Zenith delay and water vapour at the points: {name}",
        series.plural(len(names), "point") + (f", the first {MAX_POINTS} are drawn" if len(names) > MAX_POINTS else "")
        + "; the delay without its mean, so that different heights fit in one picture", 2, 6.4)
    date = style.mjd_to_date(t["mjd_gps"])
    for k, point in enumerate(shown):
        here = label == point
        ztd, color = t["ztd_mm"][here], style.CATEGORICAL[k]
        height = t["height_m"][here][0]
        axes[0].plot(date[here], ztd - np.nanmean(ztd), "o-", color=color, lw=1.4, ms=4, clip_on=False,
                     label=f"{point}, {height:.0f} m: mean {np.nanmean(ztd):.0f} mm")
        axes[1].plot(date[here], t["iwv_kg_m2"][here], "o-", color=color, lw=1.4, ms=4, clip_on=False)
    axes[0].set_ylabel("ZTD minus mean [mm]")
    axes[1].set_ylabel(f"IWV [{KG_M2}]")
    style.legend_above(axes[0], min(3, len(shown)))
    series.finish_time(axes, np.unique(date))
    return fig
