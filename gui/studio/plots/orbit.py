"""
Plots of loki_orbit.

orbit_[dataset]_track.csv:
    ground_track  track of the satellite on the map of the Earth, in the sunlight and in the shadow
    elements      height and elements of the orbit in time
    forces        how far the single forces move the satellite from the ellipse of Kepler
orbit_[dataset]_passes.csv:
    pass_times    passes over the place by date and hour
orbit_[dataset]_sky.csv:
    sky_tracks    the highest passes on the sky of the place
orbit_[dataset]_fit.csv:
    fit_models    how far the ellipse and the better models are from the measured positions
    fit_residuals measured minus determined position: up, along the flight and across it
orbit_[dataset]_lagrange.csv:
    mean_elements slow changes of the elements by the equations of Lagrange and the numerical orbit
    force_rates   what each force does with each element
"""

from __future__ import annotations

import os
from typing import Iterator, Tuple

import numpy as np
from matplotlib.collections import PolyCollection
from matplotlib.figure import Figure
from matplotlib.lines import Line2D
from matplotlib.patches import Patch

from . import style
from .names import PLOTTERS
from .table import Table
from .world import outlines

PROGRAM = "loki_orbit"
SHADOW = style.BLUE_DARK
LAND, SEA = "#dcdcd6", "#f6f8fa"
FORCES = (("flattening_km", "Flattening of the Earth (J2)", style.BLUE),
          ("gravity_km", "Rest of the gravity field", "#00b894"),
          ("moon_km", "Moon", "#6a4ce2"), ("sun_km", "Sun", "#f2a600"),
          ("sunlight_km", "Pressure of the sunlight", style.ORANGE))
MODELS = {"ellipse": ("Ellipse of Kepler", style.INK_SOFT), "flattening": ("+ flattening of the Earth", style.BLUE),
          "gravity": ("+ rest of the gravity field", "#00b894"), "moon": ("+ Moon", "#6a4ce2"),
          "sun": ("+ Sun", "#f2a600"), "sunlight": ("+ pressure of the sunlight", style.ORANGE)}
RATES = {"flattening": ("Flattening (J2)", style.BLUE), "zonal": ("Other zonal terms", "#00b894"),
         "resonance": ("Resonance", "#d63384"), "moon": ("Moon", "#6a4ce2"), "sun": ("Sun", "#f2a600"),
         "sunlight": ("Sunlight", style.ORANGE)}
SMALLEST_KM = 1e-6          # of the logarithmic axis
MAX_TRACKS = 8              # passes on one sky
MAX_DAYS = 60               # rows of the plot of passes
COMPASS = ("N", "NE", "E", "SE", "S", "SW", "W", "NW")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["orbit"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    suffix = names.suffix(stem)
    if suffix == "_track":
        t = Table(csv_path, ("mjd_local", "hours", "latitude_deg", "longitude_deg", "height_km",
                             "sunlit", "a_km", "e", "satellite"), PROGRAM)
        yield "ground_track", ground_track(t)
        yield "elements", elements(t)
        if any(column in t for column, _, _ in FORCES):
            yield "forces", forces(t)
    elif suffix == "_passes":
        t = Table(csv_path, ("satellite", "rise_mjd", "set_mjd", "top_elevation_deg"), PROGRAM)
        if len(t.text("satellite")) and t.text("satellite")[0]:
            yield "pass_times", pass_times(t)
    elif suffix == "_fit":
        t = Table(csv_path, ("mjd_local", "hours", "up_m", "along_m", "across_m", "used", "suspicious", "model",
                             "model_rms_m", "satellite"), PROGRAM)
        yield "fit_models", fit_models(t)
        yield "fit_residuals", fit_residuals(t)
    elif suffix == "_lagrange":
        t = Table(csv_path, ("mjd_local", "days", "a_km", "e", "inclination_deg", "node_deg", "perigee_deg", "force",
                             "satellite"), PROGRAM)
        yield "mean_elements", mean_elements(t)
        if any(t.text("force")):
            yield "force_rates", force_rates(t)
    else:
        t = Table(csv_path, ("pass", "azimuth_deg", "elevation_deg", "visible"), PROGRAM)
        if len(t["pass"]):
            yield "sky_tracks", sky_tracks(t)


def _times(t: Table) -> str:
    local = t.text("local")
    return f"{local[0][:16]} to {local[-1][:16]} {t.text('time_zone')[0]}"


def ground_track(t: Table) -> Figure:
    fig = style.figure(f"Track on the Earth: {t.text('satellite')[0]}",
                       f"{_times(t)}, {t.text('model')[0]}", 6.0)
    ax = fig.subplots()
    ax.set_facecolor(SEA)
    ax.add_collection(PolyCollection(outlines(), facecolor=LAND, edgecolor="white", lw=0.4, zorder=1))
    lon, lat, lit = t["longitude_deg"], t["latitude_deg"], t["sunlit"] > 0
    # Each piece between two positions belongs to the light of its first one.
    wrap = np.diff(lon, prepend=lon[0])
    cut = np.flatnonzero(np.abs(wrap) > 180)
    x, y, light = lon.copy(), lat.copy(), lit.copy()
    for k in cut[::-1]:     # the line goes over the edge of the map
        side = 180.0 if lon[k - 1] > 0 else -180.0
        step = (lon[k] - lon[k - 1] + 540) % 360 - 180
        part = (side - lon[k - 1]) / step if step else 0.0
        middle = lat[k - 1] + part * (lat[k] - lat[k - 1])
        x = np.insert(x, k, [side, np.nan, -side])
        y = np.insert(y, k, [middle, np.nan, middle])
        light = np.insert(light, k, [lit[k - 1]] * 3)
    for mask, color, label in ((light, style.ORANGE, "Satellite in the sunlight"),
                               (~light, SHADOW, "Satellite in the shadow of the Earth")):
        if not mask.any():
            continue
        keep = mask.copy()
        keep[1:] |= mask[:-1]       # to the next position
        ax.plot(np.where(keep, x, np.nan), np.where(keep, y, np.nan), color=color, lw=1.8, label=label, zorder=2)
    ax.plot(lon[0], lat[0], "o", ms=9, mfc="white", mec=style.INK, mew=1.8, ls="none", label="Beginning", zorder=3)
    ax.plot(lon[-1], lat[-1], "s", ms=8, mfc=style.INK, mec="white", mew=1, ls="none", label="End", zorder=3)
    ax.set_xlim(-180, 180)
    ax.set_ylim(-90, 90)
    ax.set_aspect("equal")
    ax.set_xticks(range(-180, 181, 60), [_degrees(v, "W", "E") for v in range(-180, 181, 60)])
    ax.set_yticks(range(-90, 91, 30), [_degrees(v, "S", "N") for v in range(-90, 91, 30)])
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def _degrees(value: int, below: str, above: str) -> str:
    side = "" if value in (0, 180, -180) else (above if value > 0 else below)
    return f"{abs(value)}\N{DEGREE SIGN}{side}"


def elements(t: Table) -> Figure:
    fig = style.figure(f"Elements of the orbit: {t.text('satellite')[0]}",
                       "Ellipse that touches the orbit at each time, system GCRS", 7.4)
    axes = fig.subplots(3, 2, sharex=True)
    date = style.mjd_to_date(t["mjd_local"])
    for ax, column, label in zip(axes.flat, ("height_km", "a_km", "e", "inclination_deg", "node_deg", "perigee_deg"),
                                 ("Height [km]", "Semi-major axis [km]", "Eccentricity", "Inclination [deg]",
                                  "Node [deg]", "Argument of perigee [deg]")):
        y = t[column]
        if column in ("node_deg", "perigee_deg"):
            y = np.degrees(np.unwrap(np.radians(y)))
        ax.plot(date, y, color=style.BLUE, lw=1.4)
        ax.set_ylabel(label)
        ax.ticklabel_format(axis="y", useOffset=False, style="plain")
        ax.margins(x=0.01)
        smallest = 1e-3 * abs(float(np.nanmean(y))) if column in ("height_km", "a_km") else 1e-5
        if np.ptp(y) < smallest:        # not only rounding errors
            middle = float(np.nanmean(y))
            ax.set_ylim(middle - smallest, middle + smallest)
    for ax in axes[2]:
        style.date_axis(ax)
        ax.set_xlabel(f"Local time ({t.text('time_zone')[0]})")
    fig.align_ylabels(axes)
    return fig


def forces(t: Table) -> Figure:
    fig = style.figure(f"How far the forces move the satellite: {t.text('satellite')[0]}",
                       "Distance from the ellipse of Kepler, when each force acts alone", 5.4)
    ax = fig.subplots()
    hours = t["hours"]
    for column, label, color in FORCES:
        if column in t:
            y = t[column]
            ax.plot(hours[1:], np.maximum(y[1:], SMALLEST_KM), color=color, lw=2, label=label)
    total = np.sqrt(t["up_km"] ** 2 + t["along_km"] ** 2 + t["across_km"] ** 2)
    ax.plot(hours[1:], np.maximum(total[1:], SMALLEST_KM), color=style.INK, lw=1.2, ls=(0, (5, 3)), label="This orbit")
    ax.set_yscale("log")
    ax.set_ylabel("Distance from the ellipse [km]")
    ax.set_xlabel("Hours from the beginning")
    ax.margins(x=0.01)
    fig.legend(loc="outside lower center", ncols=5)
    return fig


def _length(metres: float) -> str:
    if metres >= 1000:
        return f"{metres / 1000:.3g} km" if metres < 1e6 else f"{metres / 1000:.0f} km"
    return f"{metres:.3g} m" if metres >= 0.1 else f"{metres * 1000:.3g} mm"


def fit_models(t: Table) -> Figure:
    fig = style.figure(f"What the forces explain: {t.text('satellite')[0]}",
                       "Each model adds one force, its orbit is fitted to the same positions", 5.4)
    left, right = fig.subplots(1, 2, width_ratios=(1, 1.5))
    hours = t["hours"]
    names = [name for name in t.text("model") if name]
    rms = t["model_rms_m"][:len(names)]
    known = rms[np.isfinite(rms) & (rms > 0)]
    lowest = 10 ** np.floor(np.log10(known.min()) - 0.3) if len(known) else 1e-3
    for row, (name, value) in enumerate(zip(names, rms)):
        label, color = MODELS[name]
        if not np.isfinite(value):
            left.text(lowest * 1.2, row, "does not fit", va="center", color=style.INK_SOFT)
            continue
        left.barh(row, max(value, lowest), height=0.62, color=color)
        left.text(max(value, lowest) * 1.15, row, _length(value), va="center", color=style.INK)
        right.plot(hours, np.maximum(t[f"{name}_m"], lowest / 10), color=color, lw=1.8, label=label)
    left.set_yticks(range(len(names)), [MODELS[name][0] for name in names])
    left.set_ylim(len(names) - 0.5, -0.5)
    left.set_xscale("log")
    highest = known.max() if len(known) else 1.0
    left.set_xlim(lowest, highest * (highest / lowest) ** 0.3)      # room for the numbers
    left.set_xlabel("RMS distance from the positions [m]")
    left.grid(axis="y", visible=False)
    right.set_yscale("log")
    right.set_xlabel("Hours from the first position")
    right.set_ylabel("Distance from the position [m]")
    right.margins(x=0.01)
    return fig


def fit_residuals(t: Table) -> Figure:
    used, odd = t["used"] > 0, t["suspicious"] > 0
    parts = np.array([t["up_m"], t["along_m"], t["across_m"]])
    rms = float(np.sqrt(np.mean(np.sum(parts[:, used] ** 2, axis=0))))
    note = f", left out {int((~used).sum())}" if (~used).any() else ""
    fig = style.figure(f"Measured minus determined position: {t.text('satellite')[0]}",
                       f"RMS distance {_length(rms)}, {len(used)} positions{note}", 6.4)
    axes = fig.subplots(3, 1, sharex=True, sharey=True)
    date = style.mjd_to_date(t["mjd_local"])
    # Positions that were left out can be far away, they stay at the edge.
    limit = 1.25 * float(np.abs(parts[:, used]).max()) or 1.0
    for ax, y, label in zip(axes, parts, ("Up [m]", "Along the flight [m]", "Across it [m]")):
        ax.axhline(0, color=style.INK_SOFT, lw=0.8)
        fine = used & ~odd
        ax.plot(date[fine], y[fine], "o", ms=3.5, color=style.BLUE, label="Position")
        for mask, marker, color, text in ((used & odd, "D", style.ORANGE, "Suspicious"),
                                          (~used, "X", style.ORANGE, "Left out, at the edge if farther")):
            if mask.any():
                ax.plot(date[mask], np.clip(y[mask], -limit * 0.96, limit * 0.96), marker, ms=7, color=color,
                        mec="white", mew=0.6, label=text, clip_on=False)
        ax.set_ylabel(label)
        ax.set_ylim(-limit, limit)
        ax.margins(x=0.01)
    style.date_axis(axes[-1])
    axes[-1].set_xlabel(f"Local time ({t.text('time_zone')[0]})")
    fig.align_ylabels(axes)
    handles, labels = axes[0].get_legend_handles_labels()
    if len(handles) > 1:
        fig.legend(handles, labels, loc="outside lower center", ncols=3)
    return fig


def mean_elements(t: Table) -> Figure:
    compared = "numerical_a_km" in t
    fig = style.figure(f"Slow changes of the orbit: {t.text('satellite')[0]}",
                       "Mean elements by the equations of Lagrange"
                       + (" and by the numerical orbit with the same forces" if compared else ""), 7.6)
    axes = fig.subplots(3, 2, sharex=True)
    date = style.mjd_to_date(t["mjd_local"])
    dots = slice(None, None, max(1, len(date) // 25))

    def turned(y: np.ndarray, near: np.ndarray) -> np.ndarray:
        return near + (y - near + 180) % 360 - 180

    for ax, column, label in zip(axes.flat, ("a_km", "e", "inclination_deg", "node_deg", "perigee_deg"),
                                 ("Semi-major axis [km]", "Eccentricity", "Inclination [deg]", "Node [deg]",
                                  "Argument of perigee [deg]")):
        y, angle = t[column], column in ("node_deg", "perigee_deg")
        if angle:
            y = np.degrees(np.unwrap(np.radians(y)))
        if compared:
            swings, mean = t["osculating_" + column], t["numerical_" + column]
            if angle:
                swings, mean = turned(swings, y), turned(mean, y)
            ax.plot(date, swings, color="#c9cdd2", lw=0.8, zorder=1, label="Numerical orbit")
            ax.plot(date[dots], mean[dots], "o", ms=5, mfc="white", mec=style.ORANGE, mew=1.3, zorder=3,
                    label="Numerical orbit without periodic changes")
        ax.plot(date, y, color=style.BLUE, lw=2, zorder=2, label="Equations of Lagrange")
        ax.set_ylabel(label)
        ax.ticklabel_format(axis="y", useOffset=False, style="plain")
        ax.margins(x=0.01)
    last = axes[2, 1]
    if compared:
        for column, label, color in (("axis_difference_m", "Semi-major axis", style.BLUE),
                                     ("shape_difference_m", "Shape", "#00b894"), ("plane_difference_m", "Plane", "#6a4ce2")):
            last.plot(date, np.abs(t[column]), color=color, lw=1.4, label=label)
        last.set_ylabel("Difference [m]")
        last.set_ylim(0, 1.35 * max(float(np.nanmax(np.abs(t[c]))) for c in
                                    ("axis_difference_m", "shape_difference_m", "plane_difference_m")) or 1.0)
        last.legend(loc="upper left", ncols=3)
        last.margins(x=0.01)
    else:
        last.set_visible(False)
        axes[1, 1].tick_params(labelbottom=True)
    for ax in axes[2]:
        style.date_axis(ax)
        ax.set_xlabel(f"Local time ({t.text('time_zone')[0]})")
    fig.align_ylabels(axes)
    fig.legend(*axes[0, 0].get_legend_handles_labels(), loc="outside lower center", ncols=3)
    return fig


def force_rates(t: Table) -> Figure:
    names = [name for name in t.text("force") if name]
    fig = style.figure(f"What the forces do with the orbit: {t.text('satellite')[0]}",
                       "Mean change of the elements in one day, each element has its own scale", 1.9 + 0.42 * len(names))
    axes = fig.subplots(1, 5, sharey=True)
    for ax, column, scale, label in zip(axes, ("force_a_m_day", "force_e_day", "force_inclination_deg_day",
                                               "force_node_deg_day", "force_perigee_deg_day"), (1, 1e6, 1, 1, 1),
                                        ("Semi-major axis\n[m]", "Eccentricity\n[millionths]", "Inclination\n[deg]",
                                         "Node\n[deg]", "Argument of perigee\n[deg]")):
        values = t[column][:len(names)] * scale
        largest = float(np.nanmax(np.abs(values))) or 1.0
        for row, (name, value) in enumerate(zip(names, values)):
            ax.barh(row, value, height=0.5, color=RATES[name][1])
            side = -1 if value > 0 else 1       # the number is on the free side of the axis
            small = abs(value) < 1e-3 * largest
            ax.text(side * 0.06 * largest, row, "0" if small else style.signed(value, 2), va="center",
                    ha="left" if side > 0 else "right", fontsize=8.5, color=style.INK)
        ax.axvline(0, color=style.INK_SOFT, lw=0.9)
        ax.set_xlim(-1.15 * largest, 1.15 * largest)
        ax.set_xticks([])
        ax.set_title(label, fontsize=9.5)
        ax.grid(visible=False)
    axes[0].set_yticks(range(len(names)), [RATES[name][0] for name in names])
    axes[0].set_ylim(len(names) - 0.5, -0.5)
    return fig


def pass_times(t: Table) -> Figure:
    rise, sets, top = t["rise_mjd"], t["set_mjd"], t["top_elevation_deg"]
    seen_from, seen_to = t["visible_from_mjd"], t["visible_to_mjd"]
    first = int(np.floor(rise.min()))
    days = min(int(np.floor(sets.max())) - first + 1, MAX_DAYS)
    satellites = len(set(t.text("satellite")))
    what = t.text("satellite")[0] if satellites == 1 else f"{satellites} satellites"
    fig = style.figure(f"Passes over {t.text('site')[0].replace('_', ' ')}: {what}",
                       f"{len(rise)} passes over {t.scalar('min_elevation_deg'):g}\N{DEGREE SIGN}, visible by eye "
                       f"{int(np.isfinite(seen_from).sum())}", min(11.0, 2.6 + 0.34 * max(days, 4)))
    ax = fig.subplots()
    color = style.SEQUENTIAL

    def bars(begin: float, end: float, **look) -> None:
        for day in range(int(np.floor(begin)), int(np.floor(end)) + 1):
            row = day - first
            a, b = max(begin, day), min(end, day + 1)
            if 0 <= row < days and b > a:
                # Short passes stay visible.
                width = max((b - a) * 24, 0.06)
                ax.barh(row, width, left=(a - day) * 24, **look)

    for a, b, high, sa, sb in zip(rise, sets, top, seen_from, seen_to):
        bars(a, b, height=0.62, color=color(0.25 + 0.7 * max(high, 0) / 90))
        if np.isfinite(sa):
            bars(sa, sb, height=0.16, color=style.ORANGE)
    ax.set_ylim(days - 0.5, -0.5)
    step = max(1, days // 20)
    ax.set_yticks(range(0, days, step), [str(style.mjd_to_date(np.array([first + k]))[0])[:10]
                                         for k in range(0, days, step)])
    ax.set_xlim(0, 24)
    ax.set_xticks(range(0, 25, 3), [f"{h}:00" for h in range(0, 25, 3)])
    ax.set_xlabel(f"Local time ({t.text('time_zone')[0]})")
    fig.legend(handles=[Patch(facecolor=color(0.25 + 0.7 * h / 90), label=f"Highest point {h}\N{DEGREE SIGN}")
                        for h in (10, 45, 90)]
               + [Patch(facecolor=style.ORANGE, label="Visible by eye")],
               loc="outside lower center", ncols=4)
    return fig


def sky_tracks(t: Table) -> Figure:
    number, elevation = t["pass"].astype(int), t["elevation_deg"]
    names = t.text("pass_name")
    seen = t["visible"] > 0
    passes = np.unique(number)
    # First those that can be seen, then the highest ones.
    passes = sorted(passes, key=lambda k: (not seen[number == k].any(), -elevation[number == k].max()))
    shown = sorted(passes[:MAX_TRACKS])
    note = "" if len(shown) == len(passes) else f", {len(shown)} of {len(passes)} passes"
    fig = style.figure(f"Passes on the sky: {t.text('site')[0].replace('_', ' ')}",
                       f"Centre = zenith, edge = horizon, the arrow shows the flight{note}", 7.0)
    ax = fig.add_subplot(projection="polar")
    ax.set_theta_zero_location("N")
    ax.set_theta_direction(-1)
    ax.set_ylim(0, 90)
    ax.set_yticks([30, 60], ["60\N{DEGREE SIGN}", "30\N{DEGREE SIGN}"])
    ax.set_rlabel_position(20)
    ax.set_xticks(np.radians(np.arange(0, 360, 45)), COMPASS)
    for k, color in zip(shown, style.CATEGORICAL):
        mine = number == k
        angle, zenith, bright = np.unwrap(np.radians(t["azimuth_deg"][mine])), 90 - elevation[mine], seen[mine]
        ax.plot(angle, zenith, color=color, lw=1.2, label=names[k - 1])
        if bright.any():
            ax.plot(np.where(bright, angle, np.nan), zenith, color=color, lw=3.6, solid_capstyle="round")
        middle = len(angle) * 2 // 3
        if 0 < middle < len(angle) - 1:
            ax.annotate("", (angle[middle + 1], zenith[middle + 1]), (angle[middle], zenith[middle]),
                        arrowprops={"arrowstyle": "-|>", "color": color, "lw": 1.2, "mutation_scale": 14})
    handles, _ = ax.get_legend_handles_labels()
    handles.append(Line2D([], [], color=style.INK_SOFT, lw=3.6, label="Visible by eye"))
    fig.legend(handles=handles, loc="outside right center")
    return fig
