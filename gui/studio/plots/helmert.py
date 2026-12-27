"""
Plots of loki_helmert.

helmert_[dataset]_points.csv:
    residual_map   enlarged residuals of the identical points as arrows on a map
    residuals      residuals of every point in the three axes with their accuracy
helmert_[dataset]_parameters.csv:
    correlation    correlations of the estimated parameters
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import style
from .ellipses import round_down, length_unit, metres_per_unit
from .names import series_name, table_kind
from .table import Table

DEG = "\N{DEGREE SIGN}"
MAX_LABELS = 40
SHARE = 0.15        # longest arrow, share of the map width
MAX_LEFT_OUT = 2.0  # longest arrow of a point left out, relative to the others
CONFIDENCE = 1.96   # standard deviations of a 95 % interval
ROLES = (("identical", "identical point", "o", style.BLUE),
         ("left_out", "left out", "X", style.ORANGE),
         ("transformed", "only transformed", "s", "white"))


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("helmert", csv_path)
    if table_kind("helmert", csv_path) == "_parameters":
        t = Table(csv_path, ("parameter", "value", "sigma", "unit"), "loki_helmert")
        if np.count_nonzero(t["sigma"] > 0) > 1:
            yield "correlation", correlation(name, t)
        return
    t = Table(csv_path, ("point", "role", "x_m", "y_m", "residual_x_m"), "loki_helmert")
    yield "residual_map", residual_map(name, t)
    yield "residuals", residuals(name, t)


def _axes(t: Table) -> Tuple[Tuple[str, str], ...]:
    """Column letter and title of the three axes of the residuals."""
    if "residual_e_m" in t:
        return (("e", "East"), ("n", "North"), ("u", "Up"))
    if "z_m" not in t:
        return (("x", "Y"), ("y", "X")) if _to_south(t) else (("x", "East"), ("y", "North"))
    return (("x", "X"), ("y", "Y"), ("z", "Z"))


def _to_south(t: Table) -> bool:
    """Plane coordinates Y to the west and X to the south, as in S-JTSK."""
    return t.label("axes") == "yx"


def _summary(t: Table) -> str:
    role = t.text("role")
    left = role.count("left_out")
    n = len(role) - role.count("transformed")
    return f"{n} identical points" + (f", {left} left out" if left else "")


def residual_map(name: str, t: Table) -> Figure:
    axes = _axes(t)
    earth = "lat_deg" in t
    x, y = (t["lon_deg"], t["lat_deg"]) if earth else (t["x_m"], t["y_m"])
    dx, dy = t[f"residual_{axes[0][0]}_m"], t[f"residual_{axes[1][0]}_m"]
    kx, ky = metres_per_unit(y, earth)
    south = _to_south(t)
    role = np.array(t.text("role"))

    width = max(np.ptp(x) * kx, np.ptp(y) * ky)
    size = np.hypot(dx, dy)
    longest = np.nanmax(size[role == "identical"])
    factor = round_down(SHARE * width / longest) if longest > 0 and width > 0 else 0.0
    unit, label = length_unit(longest)
    note = (f", arrows enlarged {factor:,.0f} times" if factor >= 1 else
            f", arrows enlarged {factor:g} times" if factor > 0 else "")
    fig = style.figure(f"Residuals on the map: {name}",
                       f"{_summary(t)}, longest arrow {longest / unit:.3g} {label}{note}", 6.4)
    ax = fig.subplots()
    for key, text, marker, color in ROLES:
        mine = role == key
        if mine.any():
            ax.plot(x[mine], y[mine], ls="none", marker=marker, ms=7, mfc=color,
                    mec=style.INK if color == "white" else "white", mew=0.9, label=text, zorder=3)
    if factor > 0:
        for key, _, _, color in ROLES[:2]:
            for i in np.flatnonzero(role == key):
                # A gross error would leave the map; its size is written at the point.
                k = factor * min(1.0, MAX_LEFT_OUT * longest / max(size[i], longest))
                ax.annotate("", (x[i] + k * dx[i] / kx, y[i] + k * dy[i] / ky),
                            (x[i], y[i]), arrowprops={"arrowstyle": "-|>", "color": color,
                                                      "lw": 1.6, "shrinkA": 0, "shrinkB": 0})
                # Annotations do not widen the axes.
                ax.plot(x[i] + k * dx[i] / kx, y[i] + k * dy[i] / ky, alpha=0)
    if len(x) <= MAX_LABELS:
        names = [f"{p} ({v / unit:.3g} {label})" if r == "left_out" else p
                 for p, r, v in zip(t.text("point"), role, size)]
        for text, px, py, u in zip(names, x, y, np.nan_to_num(-dx if south else dx)):
            ax.annotate(text, (px, py), xytext=(-8 if u > 0 else 8, 0), fontsize=9,
                        textcoords="offset points", va="center", ha="right" if u > 0 else "left")
    ax.margins(0.1)
    ax.set_aspect(ky / kx, adjustable="datalim")
    for axis in (ax.xaxis, ax.yaxis):
        axis.get_major_formatter().set_useOffset(False)
        axis.get_major_formatter().set_scientific(False)
    ax.locator_params(nbins=6)
    if south:                           # north stays at the top
        ax.invert_xaxis()
        ax.invert_yaxis()
    ax.set_xlabel(f"Longitude [{DEG}]" if earth else "Y [m]" if south else "X [m]")
    ax.set_ylabel(f"Latitude [{DEG}]" if earth else "X [m]" if south else "Y [m]")
    fig.legend(loc="outside lower center", ncols=3)
    return fig


def residuals(name: str, t: Table) -> Figure:
    axes = _axes(t)
    role = np.array(t.text("role"))
    rows = np.flatnonzero(role != "transformed")
    left = role[rows] == "left_out"
    values = np.array([t[f"residual_{a}_m"][rows] for a, _ in axes])
    sigma = CONFIDENCE * np.array([t[f"sigma_residual_{a}_m"][rows] for a, _ in axes])
    unit, label = length_unit(np.nanmax(np.abs(values)))
    fig = style.figure(f"Residuals: {name}",
                       f"{_summary(t)}, target minus transformed source; the band is where 95 % "
                       "of the residuals should be", 1.0 + 2.0 * len(axes))
    at = np.arange(len(rows))
    many = len(rows) > MAX_LABELS
    for ax, (_, title), v, s in zip(fig.subplots(len(axes), 1, sharex=True), axes, values, sigma):
        ax.bar(at, 2 * s / unit, bottom=-s / unit, width=1.0 if many else 0.7, color=style.BAND)
        ax.axhline(0, color="#b5b5b5", lw=0.8)
        for mine, color, marker in ((~left, style.BLUE, "o"), (left, style.ORANGE, "X")):
            ax.plot(at[mine], v[mine] / unit, ls="none", marker=marker, ms=3 if many else 6,
                    color=color)
        ax.use_sticky_edges = False         # room under and above the bands
        ax.autoscale_view()
        ax.set_title(title)
        ax.set_ylabel(f"[{label}]")
        ax.grid(axis="x", visible=False)
    if many:
        ax.set_xlabel("Identical point, in the order of the source file")
    else:
        names = [t.text("point")[i] for i in rows]
        ax.set_xticks(at, names, rotation=90 if max(map(len, names)) * len(names) > 110 else 0)
    if left.any():
        ax.plot([], [], ls="none", marker="X", color=style.ORANGE, label="left out")
        fig.legend(*ax.get_legend_handles_labels(), loc="outside lower center")
    return fig


def correlation(name: str, t: Table) -> Figure:
    free = np.flatnonzero(t["sigma"] > 0)
    labels = [t.text("parameter")[i] for i in free]
    matrix = np.array([t[f"correlation_{p}"][free] for p in labels])
    values = ", ".join(f"{p} {t['value'][i]:.4g} {t.text('unit')[i]}"
                       for p, i in zip(labels, free))
    fig = style.figure(f"Correlation of the parameters: {name}", values, 5.4)
    ax = fig.subplots()
    image = style.heatmap(ax, matrix, labels, labels, style.DIVERGING, -1.0, 1.0, ".2f")
    style.colorbar(fig, image, ax, "Correlation")
    return fig
