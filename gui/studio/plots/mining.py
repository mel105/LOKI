"""
Plots of loki_deformation, task "mining".

deformation_[dataset]_ground.csv (with _panels.csv and _places.csv of the same run):
    mine_subsidence   final subsidence, arrows show the horizontal movement
    mine_strain       final horizontal strain, extension and compression
    mine_development  subsidence at the dates of the config and at the end
deformation_[dataset]_history.csv:
    mine_history      subsidence and tilt of the points in time
"""

from __future__ import annotations

import os
from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import style
from .crust_load import Plan, arrows, surface
from .names import PLOTTERS
from .table import Table, sibling

COLUMNS = ("subsidence_m", "movement_x_m", "movement_y_m", "strain_largest_mm_m",
           "strain_smallest_mm_m")
MAX_LINES = 6           # points in the development in time
STILL = 0.02            # movement without an arrow, share of the largest one


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["deformation"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = names.series_name(stem)
    if names.suffix(stem) == "_history":
        yield "mine_history", history(name, Table(
            csv_path, ("point", "year", "subsidence_m", "tilt_x_mm_m", "tilt_y_mm_m"), "loki_deformation"))
        return
    t = Table(csv_path, ("date", "x_m", "y_m", *COLUMNS), "loki_deformation")
    panels, places = (sibling(csv_path, "_ground", s) for s in ("_panels", "_places"))
    plan = Plan(Final(t), Table(panels, ("panel",), "loki_deformation") if panels else None,
                Table(places, ("point",), "loki_deformation") if places else None, area="panel")
    yield "mine_subsidence", subsidence(name, t, plan)
    yield "mine_strain", strain(name, t, plan)
    if len(dict.fromkeys(t.text("date"))) > 1:
        yield "mine_development", development(name, t, plan)


class Final:
    """Rows of the final state in the table of all dates."""

    def __init__(self, t: Table):
        self.table = t
        self.rows = np.array(t.text("date")) == "final"

    def __contains__(self, name: str) -> bool:
        return name in self.table

    def __getitem__(self, name: str) -> np.ndarray:
        return self.table[name][self.rows]

    def label(self, name: str) -> str:
        return self.table.label(name)


def _legend(fig: Figure, plan: Plan) -> None:
    if plan.outline is not None or plan.sites is not None:
        fig.legend(*fig.axes[0].get_legend_handles_labels(), loc="outside lower center", ncols=2)


def subsidence(name: str, t: Table, plan: Plan) -> Figure:
    final = Final(t)
    s, dx, dy = final["subsidence_m"], final["movement_x_m"], final["movement_y_m"]
    length = np.hypot(dx, dy)
    fig = style.figure(f"Subsidence over the mine: {name}",
                       f"Final state, largest {s.max():.3g} m; arrows show the direction of the "
                       f"horizontal movement, largest {length.max():.3g} m", 7.2)
    ax = fig.subplots()
    surface(fig, ax, plan, s, "Subsidence [m]")
    arrows(ax, plan, dx, dy, STILL * length.max())
    plan.draw(ax)
    _legend(fig, plan)
    return fig


def strain(name: str, t: Table, plan: Plan) -> Figure:
    final = Final(t)
    a, b = final["strain_largest_mm_m"], final["strain_smallest_mm_m"]
    fig = style.figure(f"Horizontal strain over the mine: {name}",
                       f"Final state, extension up to {a.max():.3g} mm/m, compression up to "
                       f"{max(0.0, -b.min()):.3g} mm/m; the larger one of both directions", 7.2)
    ax = fig.subplots()
    surface(fig, ax, plan, np.where(np.abs(a) >= np.abs(b), a, b), "Strain [mm/m], positive = extension",
            contours=False)      # the shown direction changes on a line
    plan.draw(ax)
    _legend(fig, plan)
    return fig


def development(name: str, t: Table, plan: Plan) -> Figure:
    date, s = np.array(t.text("date")), t["subsidence_m"]
    dates = list(dict.fromkeys(date))
    columns = min(4, len(dates)) if len(dates) != 5 else 3
    rows = -(-len(dates) // columns)
    fig = style.figure(f"Development of the subsidence: {name}",
                       "All maps have the same colours", 1.0 + 3.6 * rows)
    axes = fig.subplots(rows, columns, squeeze=False, sharex=True, sharey=True)
    top = float(s.max()) or 1.0
    levels = np.linspace(0, top, 7)[1:-1]
    for ax, day in zip(axes.flat, dates):
        grid = plan.grid(s[date == day])
        image = ax.pcolormesh(plan.x, plan.y, grid, shading="gouraud", rasterized=True,
                              cmap=style.SEQUENTIAL, vmin=0, vmax=top)
        if grid.max() > levels[0]:
            ax.contour(plan.x, plan.y, grid, levels=levels, colors="white", linewidths=0.6)
        plan.draw(ax, names=False)
        ax.locator_params(nbins=3)
        ax.set_title(f"{day}: {grid.max():.3g} m", fontsize=10)
        ax.label_outer()
    for ax in axes.flat[len(dates):]:
        ax.set_visible(False)
    style.colorbar(fig, image, axes, "Subsidence [m]")
    return fig


def history(name: str, t: Table) -> Figure:
    point, year = np.array(t.text("point")), t["year"]
    s, tilt = t["subsidence_m"], np.hypot(t["tilt_x_mm_m"], t["tilt_y_mm_m"])
    points = list(dict.fromkeys(point))
    shown = points
    if len(points) > MAX_LINES:
        largest = sorted(points, key=lambda p: -s[point == p].max())[:MAX_LINES]
        shown = [p for p in points if p in largest]
    fig = style.figure(f"Points over the mine in time: {name}",
                       f"{len(shown)} of {len(points)} points, those with the largest subsidence"
                       if len(shown) < len(points) else
                       "A tilt that rises and falls = the edge of the trough passed the point", 6.4)
    upper, lower = fig.subplots(2, 1, sharex=True)
    for p, color in zip(shown, style.CATEGORICAL):
        mine = point == p
        upper.plot(year[mine], s[mine], color=color, lw=2, label=p)
        lower.plot(year[mine], tilt[mine], color=color, lw=2)
    upper.invert_yaxis()
    upper.set_ylabel("Subsidence [m]")
    lower.set_ylabel("Tilt [mm/m]")
    lower.set_ylim(bottom=0)
    lower.set_xlabel("Year")
    lower.get_xaxis().get_major_formatter().set_useOffset(False)
    lower.margins(x=0.01)
    fig.legend(loc="outside lower center", ncols=MAX_LINES)
    return fig
