"""
Plots of loki_tropo (tropo_[station]_[table].csv).

epochs:
    zenith          total zenith delay, official solutions
    gradients       more delay to the north or south, east or west (only with tropo.gradients)
intervals:
    water           pressure, wet delay and water vapour (only with the pressure)
    comparison      differences from the official solutions (only with them)
weather:
    weather_model   delay and water vapour of the weather model ERA5 and from GNSS
    decay           decay of the water vapour and of the wet delay with height (lambda, gamma)

Task combine (GNSS and ERA5 over an area, see tropo_combine.py):
map:        maps of the total and wet delay, of the water vapour and of the change that GNSS made to ERA5
stations:   errors at stations that were left out
times:      the same in time
check:      comparison of the variants A to F
points:     delay at the points of the user
"""

from __future__ import annotations

from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style, tropo_combine
from .gnss import _broken
from .names import series_name, table_kind
from .table import Table

PROGRAM = "loki_tropo"
COLORS = (style.ORANGE, style.CATEGORICAL[2], style.CATEGORICAL[6], style.CATEGORICAL[4])


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("tropo", csv_path)
    if table_kind("tropo", csv_path) in tropo_combine.KINDS:
        yield from tropo_combine.figures(csv_path, table_kind("tropo", csv_path), name)
        return
    t = Table(csv_path, ("mjd_gps", "ztd_mm"), PROGRAM)
    if table_kind("tropo", csv_path) == "_epochs":
        yield "zenith", zenith(name, t)
        if "gradient_n_mm" in t:
            yield "gradients", gradients(name, t)
    elif table_kind("tropo", csv_path) == "_weather":
        yield "weather_model", weather_model(name, t)
        yield "decay", decay(name, t)
    else:
        if np.isfinite(t["iwv_kg_m2"]).any():
            yield "water", water(name, t)
        if _official(t, "_difference_ztd_mm"):
            yield "comparison", comparison(name, t)


def _official(t: Table, column: str) -> List[Tuple[str, str]]:
    """Names of the official solutions that have any value in this column, with colours."""
    names = [c[:-len("_mjd_gps")] for c in t.names if c.endswith("_mjd_gps")]
    return [(n, COLORS[i % len(COLORS)]) for i, n in enumerate(names) if n + column in t and np.isfinite(t[n + column]).any()]


def _points(ax, t: Table, solution: str, column: str, color: str) -> None:
    ax.plot(style.mjd_to_date(t[solution + "_mjd_gps"]), t[solution + column], "o-", color=color, ms=4, lw=1.0,
            label=solution, zorder=3)


def zenith(name: str, t: Table) -> Figure:
    ztd = t["ztd_mm"]
    date, (y,) = _broken(t["mjd_gps"], ztd)
    summary = (f"{series.span(date)} GPS time, mean {np.nanmean(ztd):.1f} mm, "
               f"from {np.nanmin(ztd):.0f} to {np.nanmax(ztd):.0f} mm")
    fig, (ax,) = series.stack(f"Total zenith delay of the troposphere: {name}", summary, 1, 4.6)
    ax.plot(date, y, color=style.BLUE, lw=1.4, label="LOKI, every epoch")
    official = _official(t, "_ztd_mm")
    for solution, color in official:
        _points(ax, t, solution, "_ztd_mm", color)
    ax.set_ylabel("ZTD [mm]")
    if official:
        style.legend_above(ax, 3)
    series.finish_time([ax], date)
    return fig


def gradients(name: str, t: Table) -> Figure:
    north, east = t["gradient_n_mm"], t["gradient_e_mm"]
    date, columns = _broken(t["mjd_gps"], north, east)
    official = _official(t, "_gradient_n_mm")
    fig, axes = series.stack(
        f"Horizontal gradients of the troposphere: {name}",
        f"mean {style.signed(float(np.nanmean(north)), 2)} mm to the north, "
        f"{style.signed(float(np.nanmean(east)), 2)} mm to the east; positive means more delay in this direction",
        2, 5.6)
    top = 1.1 * max(0.5, *(float(np.nanmax(np.abs(v))) for v in (north, east)),
                    *(float(np.nanmax(np.abs(t[s + c]))) for s, _ in official
                      for c in ("_gradient_n_mm", "_gradient_e_mm")))
    for ax, y, what, column in zip(axes, columns, ("north", "east"), ("_gradient_n_mm", "_gradient_e_mm")):
        series.zero_line(ax)
        ax.plot(date, y, color=style.BLUE, lw=1.4, label="LOKI, every epoch")
        for solution, color in official:
            _points(ax, t, solution, column, color)
        ax.set_ylim(-top, top)
        ax.set_ylabel(f"To the {what} [mm]")
    if official:
        style.legend_above(axes[0], 3)
    series.finish_time(axes, date)
    return fig


def water(name: str, t: Table) -> Figure:
    iwv = t["iwv_kg_m2"]
    date, (pressure, wet, vapour) = _broken(t["mjd_gps"], t["pressure_hpa"], t["zwd_mm"], iwv)
    fig, axes = series.stack(
        f"Water vapour over the station: {name}",
        f"{series.span(date)} GPS time, mean {np.nanmean(iwv):.1f} kg/m\N{SUPERSCRIPT TWO}, "
        f"the same as {np.nanmean(iwv):.1f} mm of water", 3, 7.2, (1, 1, 1.4))
    for ax, y, what in zip(axes, (pressure, wet, vapour),
                           ("Pressure [hPa]", "Wet delay ZWD [mm]", "IWV [kg/m\N{SUPERSCRIPT TWO}]")):
        ax.plot(date, y, "o-", color=style.BLUE, lw=1.4, ms=3.5, label="LOKI")
        ax.set_ylabel(what)
    official = _official(t, "_difference_iwv_kg_m2")
    for solution, color in official:
        difference = t[solution + "_difference_iwv_kg_m2"]
        at = t[solution + "_mjd_gps"]
        # Both are at the middles of the same intervals.
        ours = np.interp(at, t["mjd_gps"], iwv)
        axes[2].plot(style.mjd_to_date(at), ours - difference, "o-", color=color, ms=4, lw=1.0, label=solution)
    if official:
        style.legend_above(axes[2], 3)
    series.finish_time(axes, date)
    return fig


def comparison(name: str, t: Table) -> Figure:
    official = _official(t, "_difference_ztd_mm")
    fig, axes = series.stack(f"LOKI minus official zenith delay: {name}",
                             f"means of {t.scalar('interval_min'):g} minutes", len(official), 1.6 + 2.2 * len(official))
    top = 1.15 * max(5.0, *(float(np.nanmax(np.abs(t[s + "_difference_ztd_mm"]))) for s, _ in official))
    for ax, (solution, color) in zip(axes, official):
        y = t[solution + "_difference_ztd_mm"]
        date = style.mjd_to_date(t[solution + "_mjd_gps"])
        series.zero_line(ax)
        ax.bar(date, y, width=0.7 * np.timedelta64(int(t.scalar("interval_min") * 60), "s"), color=color)
        ax.set_ylim(-top, top)
        ax.set_ylabel("Difference [mm]")
        spread = f", std {np.nanstd(y, ddof=1):.1f} mm" if np.isfinite(y).sum() > 1 else ""
        ax.set_title(f"{solution}: mean {style.signed(float(np.nanmean(y)), 1)} mm{spread}")
    half = np.timedelta64(int(t.scalar("interval_min") * 30), "s")
    span = style.mjd_to_date(t["mjd_gps"])
    series.finish_time(axes, np.array([span[0] - half, span[-1] + half]))
    return fig


def weather_model(name: str, t: Table) -> Figure:
    ztd, ours = t["ztd_mm"], t["gnss_ztd_mm"]
    date = style.mjd_to_date(t["mjd_gps"])
    d = (ours - ztd)[np.isfinite(ours - ztd)]
    spread = f", std {np.std(d, ddof=1):.1f} mm" if d.size > 1 else ""
    summary = (f"GNSS minus ERA5: mean {style.signed(float(np.mean(d)), 1)} mm{spread}, {d.size} times" if d.size
               else "no time with both")
    fig, axes = series.stack(f"Weather model ERA5 and GNSS: {name}", summary, 2, 6.0)
    for ax, model, gnss, what in ((axes[0], ztd, ours, "ZTD [mm]"),
                                  (axes[1], t["iwv_kg_m2"], t["gnss_iwv_kg_m2"], "IWV [kg/m\N{SUPERSCRIPT TWO}]")):
        ax.plot(date, model, "o-", color=style.ORANGE, lw=1.0, ms=5, clip_on=False, label="ERA5", zorder=3)
        ax.plot(date, gnss, "o-", color=style.BLUE, lw=1.4, ms=5, clip_on=False, label="LOKI, GNSS")
        ax.set_ylabel(what)
    style.legend_above(axes[0], 2)
    series.finish_time(axes, date)
    return fig


def decay(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd_gps"])
    wrong = t["zwd_dousa_elias_mm"] - t["zwd_mm"]
    fig, axes = series.stack(
        f"Decay of water vapour with height: {name}",
        f"wet delay by the model of Dousa and Elias minus ERA5: from {style.signed(float(np.nanmin(wrong)), 1)} "
        f"to {style.signed(float(np.nanmax(wrong)), 1)} mm", 2, 6.0)
    axes[0].plot(date, t["lambda"], "o-", color=style.BLUE, lw=1.4, ms=5, clip_on=False, label="\N{GREEK SMALL LETTER LAMDA}, water vapour")
    axes[0].plot(date, t["gamma"], "o-", color=style.ORANGE, lw=1.4, ms=5, clip_on=False, label="\N{GREEK SMALL LETTER GAMMA}, wet delay")
    axes[0].set_ylabel("Exponent of pressure")
    style.legend_above(axes[0], 2)
    axes[1].plot(date, t["zwd_mm"], "o-", color=style.BLUE, lw=1.4, ms=5, clip_on=False, label="integrated")
    axes[1].plot(date, t["zwd_dousa_elias_mm"], "o--", color=style.ORANGE, lw=1.4, ms=5, clip_on=False, label="Dousa and Elias 2014")
    axes[1].set_ylabel("Wet delay ZWD [mm]")
    style.legend_above(axes[1], 2)
    series.finish_time(axes, date)
    return fig
