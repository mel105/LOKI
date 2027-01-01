"""
Plots of loki_deformation, task "tide".

deformation_[dataset]_tide.csv:
    tide_movement  movement of the first point up, to the north and to the east
    tide_causes    shares of the Moon, the Sun and the ocean in the days when it is the highest
    tide_up        movement up of several points under each other
    tide_path      path of the points in the horizontal plane
deformation_[dataset]_globe.csv:
    tide_globe     the whole Earth when the first point is the highest
"""

from __future__ import annotations

import os
from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.collections import PolyCollection
from matplotlib.figure import Figure

from . import style
from .names import PLOTTERS
from .table import Table
from .world import outlines

MAX_POINTS = 6          # in one figure
CAUSE_DAYS = 3.0        # length of the figure with the shares
PARTS = (("moon", "Moon", style.BLUE), ("sun", "Sun", style.ORANGE), ("ocean", "Ocean", "#00b894"),
         ("correction", "Correction by frequency", "#f2a600"))
DIRECTIONS = (("up", "Up"), ("north", "North"), ("east", "East"))


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["deformation"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = names.series_name(stem)
    if names.suffix(stem) == "_globe":
        yield "tide_globe", globe(name, Table(
            csv_path, ("latitude_deg", "longitude_deg", "up_mm", "moon_latitude_deg", "sun_latitude_deg"),
            "loki_deformation"))
        return
    t = Table(csv_path, ("point", "mjd_utc", "up_mm", "north_mm", "east_mm", "moon_up_mm", "sun_up_mm"),
              "loki_deformation")
    of = np.array(t.text("point"))
    points = {p: of == p for p in dict.fromkeys(of)}
    first = next(iter(points))
    yield "tide_movement", movement(name, t, first, points[first])
    yield "tide_causes", causes(name, t, first, points[first])
    if len(points) > 1:
        yield "tide_up", up(name, t, points)
    yield "tide_path", path(name, t, points)


def _about(t: Table) -> str:
    return ("about the mean position" if t.text("permanent")[0] == "remove"
            else "from the position without tides, as in the IERS Conventions")


def _axis(ax, t: Table, label: str) -> None:
    ax.axhline(0, color=style.INK_SOFT, lw=0.8, zorder=1)
    ax.set_ylabel(label)
    style.date_axis(ax)


def _clock(t: Table) -> Tuple[np.ndarray, str]:
    """Dates of the clock in the file, its zone may change to summer time."""
    return np.array(t.text("time"), dtype="datetime64[s]"), t.text("time_zone")[0]


def movement(name: str, t: Table, point: str, rows: np.ndarray) -> Figure:
    time, zone = _clock(t)
    ranges = [np.ptp(t[f"{key}_mm"][rows]) for key, _ in DIRECTIONS]
    fig = style.figure(f"Tide of the Earth at {point}: {name}",
                       f"Range up {ranges[0]:.0f} mm, north {ranges[1]:.0f} mm, east {ranges[2]:.0f} mm; "
                       f"movement {_about(t)}", 7.6)
    axes = fig.subplots(3, 1, sharex=True, height_ratios=(2, 1, 1))
    for ax, (key, label) in zip(axes, DIRECTIONS):
        ax.plot(time[rows], t[f"{key}_mm"][rows], color=style.BLUE, lw=1.3)
        _axis(ax, t, f"{label} [mm]")
    axes[-1].set_xlabel(f"Time {zone}")
    return fig


def causes(name: str, t: Table, point: str, rows: np.ndarray) -> Figure:
    time, zone = _clock(t)
    mjd, total = t["mjd_utc"][rows], t["up_mm"][rows]
    high = mjd[int(np.argmax(total))]
    start = min(max(mjd[0], high - CAUSE_DAYS / 2), max(mjd[0], mjd[-1] - CAUSE_DAYS))
    keep = (mjd >= start - 1e-6) & (mjd <= start + CAUSE_DAYS + 1e-6)
    fig = style.figure(f"What moves {point} up and down: {name}",
                       f"Days when {point} is the highest; the thick line is the sum"
                       + (" without the permanent part" if t.text("permanent")[0] == "remove" else ""), 5.4)
    ax = fig.subplots()
    x = time[rows][keep]
    ax.plot(x, total[keep], color=style.INK, lw=2.6, label="Together", zorder=4)
    for key, label, color in PARTS:
        if f"{key}_up_mm" in t:
            ax.plot(x, t[f"{key}_up_mm"][rows][keep], color=color, lw=1.6, label=label, zorder=3)
    _axis(ax, t, "Up [mm]")
    ax.set_xlabel(f"Time {zone}")
    fig.legend(loc="outside lower center", ncols=5)
    return fig


def _shown(points: Dict[str, np.ndarray]) -> Tuple[List[str], str]:
    shown = list(points)[:MAX_POINTS]
    return shown, f"; the first {MAX_POINTS} of {len(points)} points" if len(points) > MAX_POINTS else ""


def up(name: str, t: Table, points: Dict[str, np.ndarray]) -> Figure:
    time, zone = _clock(t)
    shown, rest = _shown(points)
    fig = style.figure(f"Tide of the Earth, movement up: {name}",
                       f"The same scale in all graphs, movement {_about(t)}{rest}", 1.4 + 1.7 * len(shown))
    axes = np.atleast_1d(fig.subplots(len(shown), 1, sharex=True, sharey=True))
    for ax, p in zip(axes, shown):
        y = t["up_mm"][points[p]]
        ax.plot(time[points[p]], y, color=style.BLUE, lw=1.3)
        ax.set_title(f"{p}: range {np.ptp(y):.0f} mm")
        _axis(ax, t, "Up [mm]")
    axes[-1].set_xlabel(f"Time {zone}")
    return fig


def path(name: str, t: Table, points: Dict[str, np.ndarray]) -> Figure:
    shown, rest = _shown(points)
    columns = min(3, len(shown))
    lines = -(-len(shown) // columns)
    fig = style.figure(f"Path of the points on the horizontal plane: {name}",
                       f"Movement {_about(t)}, which is the cross{rest}", 1.2 + 3.9 * lines)
    axes = np.atleast_1d(fig.subplots(lines, columns, sharex=True, sharey=True)).ravel()
    for ax, p in zip(axes, shown):
        ax.plot(t["east_mm"][points[p]], t["north_mm"][points[p]], color=style.BLUE, lw=0.8, alpha=0.8)
        ax.plot(0, 0, "+", ms=12, mew=2, color=style.ORANGE, zorder=4)
        ax.set_title(p)
        ax.set_aspect("equal")
        ax.set_xlabel("East [mm]")
    for ax in axes[::columns]:
        ax.set_ylabel("North [mm]")
    for ax in axes[len(shown):]:
        ax.set_axis_off()
    return fig


def globe(name: str, t: Table) -> Figure:
    lat, lon = np.unique(t["latitude_deg"]), np.unique(t["longitude_deg"])
    value = t["up_mm"].reshape(len(lat), len(lon))
    fig = style.figure(f"Tide of the solid Earth: {name}",
                       f"{t.text('time')[0]}, when {t.text('highest_point')[0]} is the highest; from "
                       f"{value.min():.0f} to {value.max():.0f} mm, without the ocean", 6.2)
    ax = fig.subplots()
    limit = np.ceil(np.abs(value).max() / 100) * 100
    image = ax.contourf(lon, lat, value, levels=np.arange(-limit, limit + 1, 25), cmap=style.DIVERGING)
    ax.contour(lon, lat, value, levels=[0], colors=[style.INK_SOFT], linewidths=0.9)
    ax.add_collection(PolyCollection(outlines(), facecolor="none", edgecolor=style.INK, lw=0.5, alpha=0.6))
    for body, marker, face in (("moon", "o", "white"), ("sun", "*", "#ffd33d")):
        x, y = t.scalar(f"{body}_longitude_deg"), t.scalar(f"{body}_latitude_deg")
        size = 11 if body == "moon" else 18
        ax.plot(x, y, marker, ms=size, mfc=face, mec=style.INK, mew=1.4, ls="none", zorder=5)
        left = x > 120
        ax.annotate(f"under the {body.capitalize()}", (x, y), xytext=(-12 if left else 12, 0),
                    textcoords="offset points", ha="right" if left else "left", va="center",
                    fontweight="bold", zorder=6,
                    bbox={"boxstyle": "round,pad=0.2", "fc": "white", "ec": "none", "alpha": 0.8})
    ax.set_xlim(-180, 180)
    ax.set_ylim(-90, 90)
    ax.set_aspect("equal")
    ax.grid(visible=False)
    ax.set_xticks(range(-180, 181, 60))
    ax.set_yticks(range(-90, 91, 30))
    ax.set_xlabel("Longitude [deg]")
    ax.set_ylabel("Latitude [deg]")
    style.colorbar(fig, image, ax, "Up [mm]").set_ticks(np.arange(-limit, limit + 1, 100))
    return fig
