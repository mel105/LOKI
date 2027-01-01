"""
Plots of loki_deformation.

deformation_[dataset]_points.csv:
    movements      enlarged movements as arrows on a map, with error ellipses
    movement_test  length of every movement and the smallest one that the test finds
deformation_[dataset]_strain.csv:
    strain         triangles coloured by the change of the area, with principal strains
Tables of the task "load" are drawn by crust_load.py, of the task "mining" by mining.py,
of the task "plate" by plates.py, of the task "tide" by tides.py.
"""

from __future__ import annotations

import os
from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.collections import PolyCollection
from matplotlib.figure import Figure

from . import crust_load, mining, plates, style, tides
from .ellipses import error_ellipses, length_unit, plan_axes, round_down
from .names import PLOTTERS
from .table import Table, sibling

RESULTS = (("fixed", "fixed point", "^", style.INK),
           ("stable", "stable", "o", style.BLUE),
           ("not significant", "movement not larger than the errors", "o", style.INK_SOFT),
           ("MOVED", "moved", "o", style.ORANGE))
SHARE = 0.22        # longest arrow, share of the map width
MIN_ARROW = 0.05    # shortest arrow with a head, share of the map width
MAX_LABELS = 40     # points with a name in the map
MAX_BARS = 60       # points with a name in the test
CROSS = 0.42        # longest principal strain, share of the size of a typical triangle


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = PLOTTERS["deformation"].series_name(stem)
    kind = PLOTTERS["deformation"].suffix(stem)
    if kind in ("_map", "_distance"):
        yield from crust_load.figures(csv_path)
    elif kind in ("_ground", "_history"):
        yield from mining.figures(csv_path)
    elif kind in ("_stations", "_poles"):
        yield from plates.figures(csv_path)
    elif kind in ("_tide", "_globe"):
        yield from tides.figures(csv_path)
    elif kind == "_points":
        t = _points(csv_path)
        yield "movements", movements(name, t)
        yield "movement_test", movement_test(name, t)
    else:
        t = Table(csv_path, ("region", "point_1", "x_m", "y_m", "largest_ppm", "smallest_ppm",
                             "azimuth_deg", "dilatation_ppm", "p_value"), "loki_deformation")
        points = sibling(csv_path, "_strain", "_points")
        if points and "triangle" in t.text("region"):
            yield "strain", strain(name, t, _points(points))


def _points(path: str) -> Table:
    return Table(path, ("point", "result", "x_m", "y_m", "movement_x_m", "movement_y_m",
                        "ellipse_a_m", "detectable_m"), "loki_deformation")


def _count(n: int, word: str) -> str:
    return f"{n} {word}" + ("" if n == 1 else "s")


def _names(ax, t: Table, x: np.ndarray, y: np.ndarray) -> None:
    if len(x) > MAX_LABELS:
        return
    for p, px, py in zip(t.text("point"), x, y):
        ax.annotate(p, (px, py), xytext=(-8, 7), textcoords="offset points", fontsize=9,
                    ha="right", fontweight="bold", zorder=5,
                    bbox={"boxstyle": "round,pad=0.1", "fc": "white", "ec": "none", "alpha": 0.7})


def movements(name: str, t: Table) -> Figure:
    x, y, dx, dy = t["x_m"], t["y_m"], t["movement_x_m"], t["movement_y_m"]
    result = np.array(t.text("result"))
    length = np.hypot(dx, dy)
    major = t["ellipse_a_m"]
    longest = max(length.max(), np.max(major[np.isfinite(major)], initial=0.0))
    width = max(np.ptp(x), np.ptp(y))
    factor = round_down(SHARE * width / longest) if longest > 0 and width > 0 else 1.0
    moved = int(np.count_nonzero(result == "MOVED"))
    unit, label = length_unit(length.max())
    note = "" if t.label("datum") == "given" else ", relative to the stable points"
    fig = style.figure(f"Movements between the epochs: {name}",
                       f"{moved} of {_count(len(x), 'point')} moved, longest movement "
                       f"{length.max() / unit:.3g} {label}{note}", 7.0)
    ax = fig.subplots()
    text = error_ellipses(ax, t, x + factor * dx, y + factor * dy, degrees=False, factor=factor,
                          color=style.RAW)
    if text:
        ax.plot([], [], color=style.RAW, lw=1.4, label=text.replace("enlarged", "movements and ellipses enlarged"))
    for key, title, marker, color in RESULTS:
        mine = result == key
        if not mine.any():
            continue
        for i in np.flatnonzero(mine & (length > 0)):
            # A head on a very short arrow would point back.
            head = factor * length[i] > MIN_ARROW * width
            ax.annotate("", (x[i] + factor * dx[i], y[i] + factor * dy[i]), (x[i], y[i]), zorder=3,
                        arrowprops={"arrowstyle": "-|>" if head else "-", "color": color,
                                    "shrinkA": 0, "shrinkB": 0,
                                    "lw": 2.0 if key == "MOVED" else 1.2, "mutation_scale": 11})
        ax.plot(x[mine], y[mine], ls="none", marker=marker, ms=7, color=color, mec="white",
                zorder=4, label=title)
    _names(ax, t, x, y)
    ax.margins(0.1)
    ax.set_aspect(1.0, adjustable="datalim")
    plan_axes(ax, t.label("axes") == "yx")
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def movement_test(name: str, t: Table) -> Figure:
    result = np.array(t.text("result"))
    length = np.hypot(t["movement_x_m"], t["movement_y_m"])
    detectable = t["detectable_m"]
    unit, label = length_unit(max(length.max(), np.max(detectable[np.isfinite(detectable)], initial=0.0)))
    fig = style.figure(f"Which points moved: {name}",
                       "A movement longer than the mark is found in every direction with a "
                       f"probability of {100 * t.scalar('power'):g} %", 4.8)
    ax = fig.subplots()
    at = np.arange(len(length))
    for key, title, _, color in RESULTS:
        mine = result == key
        if mine.any() and key != "fixed":
            ax.bar(at[mine], length[mine] / unit, width=0.7, color=color, label=title)
    ax.plot(at, detectable / unit, ls="none", marker="_", ms=14, mew=2, color=style.INK,
            label=f"found with {100 * t.scalar('power'):g} %")
    ax.set_ylabel(f"Movement [{label}]")
    ax.set_ylim(bottom=0)
    ax.grid(axis="x", visible=False)
    ax.margins(x=0.01)
    if len(at) > MAX_BARS:
        ax.set_xlabel("Point, in the order of the file")
    else:
        ax.set_xticks(at, t.text("point"), rotation=90 if len(at) > 25 else 0)
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def strain(name: str, t: Table, points: Table) -> Figure:
    mine = np.array(t.text("region")) == "triangle"
    x, y = points["x_m"], points["y_m"]
    row: Dict[str, int] = {p: i for i, p in enumerate(points.text("point"))}
    corners: List[List[int]] = [[row[p] for p in c] for c in
                                zip(*(np.array(t.text(f"point_{k}"))[mine] for k in (1, 2, 3)))]
    shape = np.stack([x[corners], y[corners]], axis=-1)
    area = t["dilatation_ppm"][mine]
    real = t["p_value"][mine] < t.scalar("significance")
    fig = style.figure(f"Strain between the epochs: {name}",
                       f"{int(real.sum())} of {_count(len(area), 'triangle')} really deformed"
                       f"{'' if real.all() else ', the others are pale'}; 1 ppm = 1 mm per km", 7.2)
    ax = fig.subplots()
    limit = float(np.max(np.abs(area))) or 1.0
    collection = PolyCollection(shape, cmap=style.DIVERGING, edgecolors="white", linewidths=1.5,
                                array=area, clim=(-limit, limit), alpha=np.where(real, 1.0, 0.3))
    ax.add_collection(collection)
    # Without transparency, the bar shows the full colours.
    scale = PolyCollection([], cmap=style.DIVERGING, array=area, clim=(-limit, limit))
    style.colorbar(fig, scale, ax, "Change of the area [ppm]")

    cx, cy = shape.mean(axis=1).T
    values = {k: t[f"{k}_ppm"][mine] for k in ("largest", "smallest")}
    largest = max((float(np.max(np.abs(v[real]), initial=0.0)) for v in values.values()))
    azimuth = np.radians(t["azimuth_deg"][mine])
    if largest > 0:
        a, b = shape[:, 1] - shape[:, 0], shape[:, 2] - shape[:, 0]
        size = float(np.median(np.sqrt(np.abs(a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0]) / 2)))
        for key, turn in (("largest", 0.0), ("smallest", np.pi / 2)):
            for i in np.flatnonzero(real):
                half = 0.5 * CROSS * 2 * size * abs(values[key][i]) / largest
                u, v = half * np.sin(azimuth[i] + turn), half * np.cos(azimuth[i] + turn)
                extension = values[key][i] > 0
                ax.plot([cx[i] - u, cx[i] + u], [cy[i] - v, cy[i] + v], color=style.INK, zorder=3,
                        lw=2.2 if extension else 1.4, ls="-" if extension else (0, (2, 1.6)))
        ax.plot([], [], color=style.INK, lw=2.2, label=f"extension (longest cross {largest:.3g} ppm)")
        ax.plot([], [], color=style.INK, lw=1.4, ls=(0, (2, 1.6)), label="contraction")
    ax.plot(x, y, ls="none", marker="o", ms=5, color=style.INK, mec="white", zorder=4)
    _names(ax, points, x, y)
    ax.margins(0.08)
    ax.set_aspect(1.0, adjustable="datalim")
    plan_axes(ax, points.label("axes") == "yx")
    if largest > 0:
        fig.legend(loc="outside lower center", ncols=2)
    return fig
