"""
Plots of loki_geodesy, drawn from geodesy_[dataset]_distances.csv:

    distances    length and azimuth of the lines between the points
"""

from __future__ import annotations

from typing import Iterator, Tuple

from matplotlib.figure import Figure

from . import series, style
from .names import series_name
from .table import Table

DEG = "\N{DEGREE SIGN}"
SIDES = ("N", "NE", "E", "SE", "S", "SW", "W", "NW")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    yield "distances", distances(series_name("geodesy", csv_path), Table(
        csv_path, ("pair", "distance_m", "azimuth_fwd_deg"), "loki_geodesy"))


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
