"""
Plots of loki_deformation, task "load".

deformation_[dataset]_map.csv (with _outline.csv and _sites.csv of the same run):
    subsidence   how much the surface sinks, with the loads and the points
    horizontal   how much and where it moves sideways
deformation_[dataset]_distance.csv:
    distance     movement by a load of one million tonnes at one point
"""

from __future__ import annotations

import math
import os
from typing import Iterator, Optional, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import FuncFormatter

from . import style
from .ellipses import metres_per_unit, plan_axes
from .names import PLOTTERS
from .table import Table, sibling

ARROWS = 15             # arrows along the longer side of the map
MAX_LABELS = 40         # points with a name
MEGATONNE = 1e9         # [kg]
NEAR, FAR = 100.0, 1e6  # shown distances from the load [m]; the sign changes much farther


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["deformation"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = names.series_name(stem)
    if names.suffix(stem) == "_distance":
        yield "distance", distance(Table(csv_path, ("distance_m", "up_m_per_kg", "away_m_per_kg"),
                                         "loki_deformation"))
        return
    t = _table(csv_path)
    outline, sites = (sibling(csv_path, "_map", s) for s in ("_outline", "_sites"))
    plan = Plan(t, Table(outline, ("load",), "loki_deformation") if outline else None,
                _table(sites) if sites else None)
    yield "subsidence", subsidence(name, t, plan)
    yield "horizontal", horizontal(name, t, plan)


def _table(path: str) -> Table:
    return Table(path, ("up_m", "movement_x_m", "movement_y_m"), "loki_deformation")


class Plan:
    """Regular map with outlines of loads or mined panels and with points."""

    def __init__(self, t: Table, outline: Optional[Table], sites: Optional[Table],
                 area: str = "load"):
        self.area = area
        self.geodetic = "lon_deg" in t
        self.keys = ("lon_deg", "lat_deg") if self.geodetic else ("x_m", "y_m")
        self.south = t.label("axes") == "yx"
        self.outline, self.sites = outline, sites
        x, y = t[self.keys[0]], t[self.keys[1]]
        # Rows of the file are rows of the map.
        self.columns = int(np.argmax(y != y[0])) or len(y)
        self.x, self.y = x[:self.columns], y[::self.columns]
        kx, ky = metres_per_unit(self.y, self.geodetic)
        self.aspect = ky / kx

    def grid(self, v: np.ndarray) -> np.ndarray:
        return v.reshape(len(self.y), self.columns)

    def turn(self, x: np.ndarray) -> np.ndarray:
        """Longitudes next to the map also across the date line."""
        middle = self.x.mean()
        return x - 360.0 * np.round((x - middle) / 360.0) if self.geodetic else x

    def draw(self, ax, names: bool = True) -> None:
        if self.outline is not None:
            x, y = self.turn(self.outline[self.keys[0]]), self.outline[self.keys[1]]
            load = np.array(self.outline.text(self.area))
            for k, one in enumerate(dict.fromkeys(load)):
                i = np.flatnonzero(load == one)
                i = np.append(i, i[0])
                ax.plot(x[i], y[i], color=style.INK, lw=1.4, zorder=3,
                        label=self.area if k == 0 else None)
        ax.set_xlim(self.x[0], self.x[-1])
        ax.set_ylim(self.y[0], self.y[-1])
        if self.sites is not None:
            x, y = self.turn(self.sites[self.keys[0]]), self.sites[self.keys[1]]
            inside = ((x >= self.x[0]) & (x <= self.x[-1]) & (y >= self.y[0]) & (y <= self.y[-1]))
            ax.plot(x[inside], y[inside], ls="none", marker="o", ms=6, color=style.ORANGE,
                    mec="white", zorder=5, label="point")
            if names and inside.sum() <= MAX_LABELS:
                text = np.array(self.sites.text("point"))
                for p, px, py in zip(text[inside], x[inside], y[inside]):
                    ax.annotate(p, (px, py), xytext=(-7, 6), textcoords="offset points", fontsize=9,
                                ha="right", fontweight="bold", zorder=5,
                                bbox={"boxstyle": "round,pad=0.1", "fc": "white", "ec": "none",
                                      "alpha": 0.75})
        ax.grid(visible=False)
        ax.set_aspect(self.aspect)
        plan_axes(ax, self.south)
        if self.geodetic:
            ax.set_xlabel("Longitude [deg]")
            ax.set_ylabel("Latitude [deg]")


def unit_of(largest: float) -> Tuple[float, str]:
    return (1e-2, "cm") if largest >= 0.1 else (1e-3, "mm")


def surface(fig: Figure, ax, plan: Plan, v: np.ndarray, label: str,
            contours: bool = True) -> None:
    """Colours with contour lines; v in the unit of the label."""
    grid = plan.grid(v)
    both = v.min() < 0 < v.max()
    limit = float(np.abs(v).max()) or 1.0
    image = ax.pcolormesh(plan.x, plan.y, grid, shading="gouraud", rasterized=True,
                          cmap=style.DIVERGING if both else style.SEQUENTIAL,
                          vmin=-limit if both else v.min(), vmax=limit if both else v.max())
    if contours and np.ptp(v) > 0:
        lines = ax.contour(plan.x, plan.y, grid, levels=8, colors="white", linewidths=0.7,
                           linestyles="solid")
        ax.clabel(lines, fontsize=8, fmt="%g")
    style.colorbar(fig, image, ax, label)


def arrows(ax, plan: Plan, dx: np.ndarray, dy: np.ndarray, floor: float = 0.0) -> None:
    """Directions of a movement; none where it is shorter than floor."""
    length = np.hypot(dx, dy)
    step = max(1, math.ceil(max(len(plan.x), len(plan.y)) / ARROWS))
    pick = (slice(step // 2, None, step), slice(step // 2, None, step))
    x, y = np.meshgrid(plan.x, plan.y)
    sign = -1.0 if plan.south else 1.0      # both axes are turned on the paper
    size = np.where(length > floor, length, np.nan)
    # All have one length, a small arrow would not be seen.
    u, v = (plan.grid(sign * d / size)[pick] for d in (dx, dy))
    ax.quiver(x[pick], y[pick], u, v, angles="uv", pivot="mid", color=style.INK, zorder=4,
              scale=1.6 * ARROWS, width=0.0028)


def _mass(t: Table) -> str:
    return f"load {t.scalar('mass_kg') / MEGATONNE:,.4g} million tonnes"


def subsidence(name: str, t: Table, plan: Plan) -> Figure:
    down = -t["up_m"]
    unit, label = unit_of(np.abs(down).max())
    fig = style.figure(f"Subsidence of the surface: {name}",
                       f"Largest {down.max() / unit:.3g} {label}, {_mass(t)}; elastic movement, "
                       "it goes away with the load", 7.2)
    ax = fig.subplots()
    surface(fig, ax, plan, down / unit, f"Subsidence [{label}]"
             + (", negative = uplift" if down.min() < 0 else ""))
    plan.draw(ax)
    if plan.outline is not None or plan.sites is not None:
        fig.legend(loc="outside lower center", ncols=2)
    return fig


def horizontal(name: str, t: Table, plan: Plan) -> Figure:
    dx, dy = t["movement_x_m"], t["movement_y_m"]
    length = np.hypot(dx, dy)
    unit, label = unit_of(length.max())
    fig = style.figure(f"Horizontal movement of the surface: {name}",
                       f"Largest {length.max() / unit:.3g} {label}, {_mass(t)}; "
                       "arrows show the direction", 7.2)
    ax = fig.subplots()
    surface(fig, ax, plan, length / unit, f"Horizontal movement [{label}]")
    arrows(ax, plan, dx, dy)
    plan.draw(ax)
    if plan.outline is not None or plan.sites is not None:
        fig.legend(loc="outside lower center", ncols=2)
    return fig


def distance(t: Table) -> Figure:
    r = t["distance_m"]
    shown = (r >= NEAR) & (r <= FAR)
    down, toward = -t["up_m_per_kg"] * MEGATONNE * 1e3, -t["away_m_per_kg"] * MEGATONNE * 1e3
    fig = style.figure("Movement by a load of one million tonnes",
                       "That is a cube of water with a side of 100 m; twice the load = twice the "
                       "movement", 4.8)
    ax = fig.subplots()
    ax.loglog(r[shown] / 1e3, down[shown], color=style.BLUE, lw=2, label="down")
    ax.loglog(r[shown] / 1e3, toward[shown], color=style.ORANGE, lw=2, label="sideways, toward the load")
    plain = FuncFormatter(lambda v, _: f"{v:.9f}".rstrip("0").rstrip("."))
    ax.xaxis.set_major_formatter(plain)
    ax.yaxis.set_major_formatter(plain)
    ax.set_xlabel("Distance from the load [km]")
    ax.set_ylabel("Movement [mm]")
    fig.legend(loc="outside lower center", ncols=2)
    return fig
