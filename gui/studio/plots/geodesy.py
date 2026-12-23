"""
Plots of loki_geodesy, one for each CSV file it writes.

geodesy_[dataset]_points.csv:
    points       plan view and height of the converted points
    accuracy     standard deviation of the converted coordinates
geodesy_[dataset]_distances.csv:
    distances    length and azimuth of the lines between the points
geodesy_[dataset]_montecarlo.csv:
    montecarlo   simulated coordinates with the 95 % ellipse of the covariance
"""

from __future__ import annotations

from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import ScalarFormatter

from . import series, style
from .names import series_name, table_kind
from .table import Table

DEG = "\N{DEGREE SIGN}"
# Name and unit of the three coordinates of each system, the plan axes (x, y).
SYSTEMS = {
    "ecef": (("X [m]", "Y [m]", "Z [m]"), (0, 1)),
    "enu": (("East [m]", "North [m]", "Up [m]"), (0, 1)),
    "geod": ((f"Latitude [{DEG}]", f"Longitude [{DEG}]", "Height [m]"), (1, 0)),
    "sphere": ((f"Latitude [{DEG}]", f"Longitude [{DEG}]", "Radius [m]"), (1, 0)),
}
CHI2_95_2D = 5.991
MAX_LABELS = 25
MAX_ELLIPSES = 4
SIDES = ("N", "NE", "E", "SE", "S", "SW", "W", "NW")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("geodesy", csv_path)
    kind = table_kind("geodesy", csv_path)
    if kind == "_distances":
        yield "distances", distances(name, Table(
            csv_path, ("pair", "distance_m", "azimuth_fwd_deg"), "loki_geodesy"))
    elif kind == "_montecarlo":
        yield "montecarlo", montecarlo(name, Table(
            csv_path, ("point", "sample_1", "sample_2", "sample_3", "cov"), "loki_geodesy"))
    else:
        t = Table(csv_path, ("point", "out_1", "out_2", "out_3"), "loki_geodesy")
        yield "points", points(name, t)
        if "sigma_out_1" in t and np.isfinite(t["sigma_out_1"]).any():
            yield "accuracy", accuracy(name, t)


def _system(t: Table) -> Tuple[Tuple[str, str, str], Tuple[int, int]]:
    return SYSTEMS.get(t.label("output_system").lower(), (("1", "2", "3"), (0, 1)))


def _change(t: Table) -> str:
    return (f"{t.label('input_system').upper()} converted to "
            f"{t.label('output_system').upper()}")


def _full_numbers(ax) -> None:
    """Coordinates without an offset such as +4.07e6."""
    for axis in (ax.xaxis, ax.yaxis):
        fmt = ScalarFormatter(useOffset=False)
        fmt.set_scientific(False)
        axis.set_major_formatter(fmt)
    ax.locator_params(axis="x", nbins=5)


def points(name: str, t: Table) -> Figure:
    names, (i, j) = _system(t)
    xyz = [t[f"out_{k}"] for k in (1, 2, 3)]
    n = len(xyz[0])
    fig = style.figure(f"Coordinates: {name}", f"{series.plural(n, 'point')}, {_change(t)}", 4.8)
    a, b = fig.subplots(1, 2, width_ratios=(1.3, 1))
    a.plot(xyz[i], xyz[j], ls="none", marker="o", ms=7 if n < 200 else 3, mfc=style.BLUE,
           mec="white", mew=0.6)
    ids = [f"{p:.0f}" for p in t["point"]]
    if n <= MAX_LABELS:
        for p, x, y in zip(ids, xyz[i], xyz[j]):
            a.annotate(p, (x, y), xytext=(6, 5), textcoords="offset points", fontsize=9)
    a.margins(0.12)
    a.set_title("Plan view")
    a.set_xlabel(names[i])
    a.set_ylabel(names[j])
    _full_numbers(a)
    b.plot(np.arange(1, n + 1), xyz[2], ls="none", marker="o", ms=7 if n < 200 else 3,
           mfc=style.BLUE, mec="white", mew=0.6)
    b.set_title(names[2])
    b.set_xlabel("Point")
    b.margins(0.12)
    _full_numbers(b)
    if n <= MAX_LABELS:
        b.set_xticks(np.arange(1, n + 1), ids)
    return fig


def accuracy(name: str, t: Table) -> Figure:
    names, _ = _system(t)
    n = len(t["point"])
    fig = style.figure(f"Accuracy of the coordinates: {name}",
                       f"Standard deviation after the conversion, {_change(t)}", 4.0)
    for k, ax in enumerate(fig.subplots(1, 3), 1):
        s = t[f"sigma_out_{k}"]
        ax.bar(np.arange(1, len(s) + 1), s, width=0.65, color=style.BLUE)
        ax.set_title(names[k - 1])
        ax.set_xlabel("Point")
        ax.grid(axis="x", visible=False)
        ax.set_xlim(0.4, max(n, 2) + 0.6)
        if n <= 12:
            ax.set_xticks(np.arange(1, n + 1), [f"{p:.0f}" for p in t["point"]])
    return fig


def distances(name: str, t: Table) -> Figure:
    d, az = t["distance_m"], t["azimuth_fwd_deg"]
    n = len(d)
    km = d.max() >= 5000
    d = d / 1000 if km else d
    fig = style.figure(f"Distances: {name}",
                       f"{series.plural(n, 'line')}, method {t.label('method')}, total "
                       f"{d.sum():,.3f} {'km' if km else 'm'}",
                       1.6 + 0.38 * n if 5 <= n <= 30 else (3.4 if n < 5 else 5.0))
    ax = fig.subplots()
    if n <= 30:
        names = [f"Line {p:.0f}" for p in t["pair"]]
        bars = ax.barh(names, d, height=0.6, color=style.BLUE)
        ax.bar_label(bars, [f"{v:,.3f}, azimuth {a:.1f}{DEG} ({SIDES[int((a + 22.5) // 45) % 8]})"
                            for v, a in zip(d, az)], padding=5)
        ax.invert_yaxis()
        ax.set_xlim(0, 1.45 * d.max())
        ax.grid(axis="y", visible=False)
        ax.set_xlabel(f"Distance [{'km' if km else 'm'}]")
    else:
        ax.vlines(t["pair"], 0, d, color=style.BLUE, lw=1)
        ax.set_ylim(bottom=0)
        ax.set_xlabel("Line")
        ax.set_ylabel(f"Distance [{'km' if km else 'm'}]")
    return fig


def _covariances(t: Table) -> dict:
    out: dict = {}
    for p, r, c, v in zip(t["cov_point"], t["cov_row"], t["cov_col"], t["cov"]):
        out.setdefault(int(p), np.zeros((3, 3)))[int(r) - 1, int(c) - 1] = v
    return out


def montecarlo(name: str, t: Table) -> Figure:
    names, plan = _system(t)
    point = t["point"].astype(int)
    xyz = np.column_stack([t[f"sample_{k}"] for k in (1, 2, 3)])
    cov = _covariances(t)
    ids: List[int] = [int(p) for p in np.unique(point)][:MAX_ELLIPSES]
    pairs = (plan, (plan[0], 2))
    fig = style.figure(f"Simulated accuracy: {name}",
                       f"{int((point == ids[0]).sum()):,} simulated coordinates of each point, "
                       f"{_change(t)}. Line: 95 % ellipse from the covariance",
                       1.0 + 3.3 * len(ids))
    axes = fig.subplots(len(ids), 2, squeeze=False)
    angle = np.linspace(0, 2 * np.pi, 200)
    for row, p in zip(axes, ids):
        d = xyz[point == p]
        d = d - d.mean(axis=0)
        for ax, (i, j) in zip(row, pairs):
            ax.plot(d[:, i], d[:, j], ls="none", marker="o", ms=2.2, color="#6aabf1", mew=0,
                    alpha=0.6, rasterized=True)
            c = cov.get(p)
            if c is not None:
                c = c[np.ix_((i, j), (i, j))]
                w, v = np.linalg.eigh(c)
                e = v @ (np.sqrt(np.maximum(w, 0) * CHI2_95_2D)[:, None]
                         * np.vstack((np.cos(angle), np.sin(angle))))
                ax.plot(e[0], e[1], color=style.ORANGE, lw=2)
            ax.set_title(f"Point {p}")
            ax.set_xlabel(f"{names[i]}, difference from the mean")
            ax.set_ylabel(names[j])
            if names[i][-3:] == names[j][-3:]:
                ax.set_aspect("equal", adjustable="datalim")
    return fig
