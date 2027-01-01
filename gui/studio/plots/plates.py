"""
Plots of loki_deformation, task "plate".

deformation_[dataset]_stations.csv:
    plate_velocities   velocities of the stations and of the model on a map
    plate_differences  what is left after the rotation of the plates, with error ellipses
deformation_[dataset]_poles.csv:
    plate_poles        Euler poles with error ellipses on a map of the world
"""

from __future__ import annotations

import os
from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.collections import LineCollection, PolyCollection
from matplotlib.figure import Figure

from . import style
from .ellipses import round_down
from .names import PLOTTERS
from .table import Table
from .world import outlines

LAND = "#dcdcd6"
SEA = "#f5f8fb"
MAX_NAMES = 25          # stations with a name in the map
LONGEST = 0.09          # longest arrow, share of the map width
MARGIN = 0.12           # around the stations, share of their extent
MIN_EXTENT = 4.0        # of the map [deg]
CUT = 15.0              # longer arrows are cut, times the typical difference


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["deformation"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = names.series_name(stem)
    if names.suffix(stem) == "_poles":
        yield "plate_poles", poles(name, Table(
            csv_path, ("plate", "relative_to", "latitude_deg", "longitude_deg", "rate_deg_myr",
                       "ellipse_a_deg"), "loki_deformation"))
        return
    t = Table(csv_path, ("station", "plate", "result", "latitude_deg", "longitude_deg", "velocity_e_mm",
                         "model_e_mm", "difference_e_mm", "ellipse_a_mm"), "loki_deformation")
    yield "plate_velocities", velocities(name, t)
    yield "plate_differences", differences(name, t)


def _degrees(ax, below: str, above: str, axis) -> None:
    def text(v: float, _=None) -> str:
        v = (v + 180) % 360 - 180 if above == "E" else v
        side = "" if abs(v) < 1e-9 or abs(v) == 180 else (above if v > 0 else below)
        return f"{abs(v):g}\N{DEGREE SIGN}{side}"
    axis.set_major_formatter(text)


class Map:
    """Map with the countries; arrows and ellipses keep the directions of the compass."""

    def __init__(self, ax, lon: np.ndarray, lat: np.ndarray):
        # The map is cut in the widest gap between the stations, the Pacific stays in one piece.
        order = np.sort(lon % 360)
        gaps = np.diff(np.append(order, order[0] + 360))
        start = order[(int(np.argmax(gaps)) + 1) % len(order)]
        self.x = start + (lon - start) % 360
        self.x = self.x - 360 * round((self.x.min() + self.x.max()) / 2 / 360)
        self.y = lat
        margin = MARGIN * max(np.ptp(self.x), np.ptp(lat), MIN_EXTENT)
        west, east = self.x.min() - margin, self.x.max() + margin
        if east - west > 360:
            middle = (east + west) / 2
            west, east = middle - 180, middle + 180
        south, north = max(-90.0, lat.min() - margin), min(90.0, lat.max() + margin)
        # Near the poles a map of a small area would be stretched without a limit.
        self.stretch = 1 / max(0.2, np.cos(np.radians((south + north) / 2))) if east - west < 180 else 1.0
        self.width = max((east - west) / self.stretch, (north - south) * 1.3)
        self.ax = ax
        ax.set_facecolor(SEA)
        ax.add_collection(PolyCollection(
            [o + (shift, 0) for o in outlines() for shift in (-360, 0, 360)
             if o[:, 0].max() + shift > west and o[:, 0].min() + shift < east],
            facecolor=LAND, edgecolor="white", lw=0.5, zorder=1))
        ax.set_xlim(west, east)
        ax.set_ylim(south, north)
        ax.set_aspect(self.stretch)
        ax.grid(visible=False)
        ax.locator_params(nbins=7)
        _degrees(ax, "W", "E", ax.xaxis)
        _degrees(ax, "S", "N", ax.yaxis)

    def scale(self, longest: float) -> float:
        """Degrees of latitude for 1 mm/year."""
        return LONGEST * self.width / (longest or 1.0)

    def arrows(self, keep: np.ndarray, e: np.ndarray, n: np.ndarray, scale: float, **look):
        return self.ax.quiver(self.x[keep], self.y[keep], scale * self.stretch * e[keep], scale * n[keep],
                              angles="xy", scale_units="xy", scale=1, **look)

    def key(self, longest: float, scale: float) -> None:
        """Length of a round velocity, in a corner over the map."""
        size = round_down(longest)
        west, east = self.ax.get_xlim()
        begin, length = 0.02, size * scale * self.stretch / (east - west)
        self.ax.annotate("", (begin + length, 1.025), (begin, 1.025), xycoords="axes fraction",
                         arrowprops={"arrowstyle": "-|>", "color": style.INK, "lw": 1.6,
                                     "shrinkA": 0, "shrinkB": 0})
        self.ax.text(begin + length + 0.01, 1.025, f"{size:g} mm/year", transform=self.ax.transAxes,
                     va="center", fontsize=9.5)

    def names(self, text: List[str], keep: np.ndarray, color: str = style.INK) -> None:
        px, py = self.x[keep], self.y[keep]
        for i, (s, x, y) in enumerate(zip(np.array(text)[keep], px, py)):
            distance = np.hypot((px - x) / self.stretch, py - y)
            distance[i] = np.inf
            left = px[int(np.argmin(distance))] > x     # away from the nearest neighbour
            self.ax.annotate(s, (x, y), xytext=(-4 if left else 4, -10), textcoords="offset points",
                             ha="right" if left else "left", fontsize=8, color=color, zorder=6,
                             annotation_clip=True)


def _height(t: Table) -> float:
    lon, lat = t["longitude_deg"], t["latitude_deg"]
    return 6.4 if np.ptp(lon) > 1.5 * np.ptp(lat) else 8.0


def velocities(name: str, t: Table) -> Figure:
    e, n, me, mn = (t[c] for c in ("velocity_e_mm", "velocity_n_mm", "model_e_mm", "model_n_mm"))
    measured = np.isfinite(e)
    plates = list(dict.fromkeys(t.text("plate")))
    fig = style.figure(f"Velocities of stations and plates: {name}",
                       f"{measured.sum()} stations with a velocity, {len(plates)} "
                       + ("plates" if len(plates) > 1 else "plate")
                       + (f", {(~measured).sum()} places only computed" if (~measured).any() else ""), _height(t))
    ax = fig.subplots()
    m = Map(ax, t["longitude_deg"], t["latitude_deg"])
    longest = float(np.hypot(me, mn).max())
    scale = m.scale(longest)
    m.arrows(np.ones(len(e), bool), me, mn, scale, color=style.RAW, width=0.006, zorder=3,
             label="Model of the plate")
    m.arrows(measured, e, n, scale, color=style.INK, width=0.0018, headwidth=5, zorder=4,
             label="Given velocity")
    ax.plot(m.x[measured], m.y[measured], "o", ms=4, color=style.INK, mec="white", mew=0.6, ls="none",
            zorder=5, label="Station")
    if (~measured).any():
        ax.plot(m.x[~measured], m.y[~measured], "s", ms=5.5, color=style.ORANGE, mec="white", mew=0.6,
                ls="none", zorder=5, label="Place without a velocity")
        if (~measured).sum() <= MAX_NAMES:
            m.names(t.text("station"), ~measured)
    if len(plates) > 1:
        of = np.array(t.text("plate"))
        for p in plates:
            # On the side from which the arrows come, unless there is no space.
            x, y = m.x[of == p], m.y[of == p]
            below = mn[of == p].mean() > 0 and y.min() - ax.get_ylim()[0] > 0.1 * np.ptp(ax.get_ylim())
            ax.annotate(p, (x.mean(), y.min() if below else y.max()), xytext=(0, -20 if below else 12),
                        textcoords="offset points", ha="center",
                        fontsize=10, fontweight="bold", color=style.BLUE_DARK, zorder=7,
                        bbox={"boxstyle": "round,pad=0.15", "fc": "white", "ec": "none", "alpha": 0.8})
    m.key(longest, scale)
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def differences(name: str, t: Table) -> Figure:
    e, n = t["difference_e_mm"], t["difference_n_mm"]
    a, b, azimuth = t["ellipse_a_mm"], t["ellipse_b_mm"], np.radians(t["ellipse_azimuth_deg"])
    result = np.array(t.text("result"))
    given = np.isfinite(e)
    odd = np.char.startswith(result, "MOVES") & given
    own = (result == "left out by you") & given
    size = np.hypot(e, n)
    usual = float(np.sqrt(np.mean(size[given & ~odd & ~own] ** 2) / 2)) if (given & ~odd & ~own).any() else np.nan
    fig = style.figure(f"Differences from the rotation of plates: {name}",
                       f"Typical difference {usual:.2g} mm/year in one direction; an arrow that leaves its "
                       f"{100 * t.scalar('confidence'):g} % ellipse is more than errors"
                       + (f"\nArrows over {CUT * usual:.2g} mm/year are cut, their length is in brackets"
                          if (size[given] > CUT * usual).any() else ""), _height(t))
    ax = fig.subplots()
    m = Map(ax, t["longitude_deg"], t["latitude_deg"])
    longest = float(size[given].max()) if given.any() else 1.0
    cut = np.zeros(len(e), bool)
    if longest > CUT * usual:       # one wrong station would hide all the others
        longest = CUT * usual
        cut = given & (size > longest)
        e, n = (np.where(cut, d * longest / np.maximum(size, longest), d) for d in (e, n))
    scale = m.scale(longest)
    angle = np.linspace(0, 2 * np.pi, 60)
    u, v = a[given, None] * np.cos(angle), b[given, None] * np.sin(angle)
    s, c = np.sin(azimuth[given, None]), np.cos(azimuth[given, None])
    x = m.x[given, None] + scale * m.stretch * (u * s + v * c)
    y = m.y[given, None] + scale * (u * c - v * s)
    ax.add_collection(LineCollection(np.stack([x, y], axis=2), color=style.INK_SOFT, lw=0.8, zorder=3,
                                     label="Error ellipse"))
    for mask, color, label in ((given & ~odd & ~own, style.BLUE, "Moves with the plate"),
                               (odd, style.ORANGE, "Moves differently"),
                               (own, style.INK, "Left out by you")):
        if mask.any():
            m.arrows(mask, e, n, scale, color=color, width=0.0028, zorder=4)
            ax.plot(m.x[mask], m.y[mask], "o", ms=4.5, color=color, mec="white", mew=0.6, ls="none",
                    zorder=5, label=label)
    station = [f"{s} ({v:.2g} mm)" if c else s for s, v, c in zip(t.text("station"), size, cut)]
    m.names(station, given if given.sum() <= MAX_NAMES else odd | own)
    m.key(longest, scale)
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def poles(name: str, t: Table) -> Figure:
    keep = np.array(t.text("relative_to")) == "frame"
    lon, lat, rate = (t[c][keep] for c in ("longitude_deg", "latitude_deg", "rate_deg_myr"))
    a, b, azimuth = (t[c][keep] for c in ("ellipse_a_deg", "ellipse_b_deg", "ellipse_azimuth_deg"))
    plate = np.array(t.text("plate"))[keep]
    fig = style.figure(f"Euler poles: {name}",
                       "The plate turns about its pole counterclockwise; ellipses of errors "
                       f"{100 * t.scalar('confidence'):g} %", 6.4)
    ax = fig.subplots()
    ax.set_facecolor(SEA)
    ax.add_collection(PolyCollection(outlines(), facecolor=LAND, edgecolor="white", lw=0.4, zorder=1))
    angle = np.linspace(0, 2 * np.pi, 120)
    drawn = []
    for i in np.flatnonzero(np.isfinite(lat)):
        u, v = a[i] * np.cos(angle), b[i] * np.sin(angle)
        s, c = np.sin(np.radians(azimuth[i])), np.cos(np.radians(azimuth[i]))
        x = lon[i] + (u * s + v * c) / max(0.05, np.cos(np.radians(lat[i])))
        y = lat[i] + u * c - v * s
        ax.plot(x, y, color=style.ORANGE, lw=1.4, zorder=3)
        ax.plot(lon[i], lat[i], "o", ms=5, color=style.INK, mec="white", mew=0.7, zorder=4)
        drawn.append((f"{plate[i]}  {rate[i]:.3f}\N{DEGREE SIGN}/Myr", lon[i], lat[i],
                      max(2.0, np.ptp(x) / 2), max(2.0, np.ptp(y) / 2)))
    taken = [(x - rx, y - ry, x + rx, y + ry) for _, x, y, rx, ry in drawn]
    for label in drawn:
        _label(ax, *label, taken)
    ax.set_xlim(-180, 180)
    ax.set_ylim(-90, 90)
    ax.set_aspect("equal")
    ax.grid(visible=False)
    ax.set_xticks(range(-180, 181, 60))
    ax.set_yticks(range(-90, 91, 30))
    _degrees(ax, "W", "E", ax.xaxis)
    _degrees(ax, "S", "N", ax.yaxis)
    return fig


def _label(ax, text: str, x: float, y: float, rx: float, ry: float,
           taken: List[Tuple[float, float, float, float]]) -> None:
    """Text next to an ellipse, where it covers neither another text nor the edge of the map."""
    width, height = 2.75 * len(text), 7.0        # of the text on the map [deg]
    places = ((x + rx + 1, y), (x - rx - 1 - width, y), (x - width / 2, y + ry + height / 2 + 1),
              (x - width / 2, y - ry - height / 2 - 1),
              (x - width, y + ry + height / 2 + 1), (x, y + ry + height / 2 + 1),
              (x - width, y - ry - height / 2 - 1), (x, y - ry - height / 2 - 1))

    def free(p: Tuple[float, float]) -> bool:
        box = (p[0], p[1] - height / 2, p[0] + width, p[1] + height / 2)
        return box[0] > -180 and box[2] < 180 and box[1] > -90 and box[3] < 90 and not any(
            box[0] < o[2] and box[2] > o[0] and box[1] < o[3] and box[3] > o[1] for o in taken)

    px, py = next((p for p in places if free(p)), places[0])
    taken.append((px, py - height / 2, px + width, py + height / 2))
    ax.text(px, py, text, fontsize=9.5, va="center", zorder=5)
