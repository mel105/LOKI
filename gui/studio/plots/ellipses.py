"""Error ellipses in a plan view, shared by the programs of the Geodesy group."""

from __future__ import annotations

import math
from typing import Tuple

import numpy as np

from . import style
from .table import Table

UNITS = ((1.0, "m"), (1e-2, "cm"), (1e-3, "mm"))
METRES_PER_DEGREE = math.radians(6371008.8)
SHARE = 0.07        # largest enlarged ellipse, share of the plan width


def length_unit(largest: float) -> Tuple[float, str]:
    """Unit in which the largest value is at least 1; micrometre values stay in mm."""
    return next((u for u in UNITS if largest >= u[0]), UNITS[-1])


def round_down(v: float) -> float:
    """1, 2 or 5 times a power of ten, not larger than v."""
    power = 10.0 ** math.floor(math.log10(v))
    return next(k * power for k in (5, 2, 1) if k * power <= v * (1 + 1e-9))


def metres_per_unit(y: np.ndarray, degrees: bool) -> Tuple[float, float]:
    """Metres in one unit of the x and y axis; for degrees x is the longitude, y the latitude."""
    if not degrees:
        return 1.0, 1.0
    middle = math.radians(float(np.mean(y)))
    return METRES_PER_DEGREE * max(1e-3, math.cos(middle)), METRES_PER_DEGREE


def plan_axes(ax, south: bool) -> None:
    """Axes in metres; south = Y, X of S-JTSK, turned so that north stays at the top."""
    for axis in (ax.xaxis, ax.yaxis):
        axis.get_major_formatter().set_useOffset(False)
        axis.get_major_formatter().set_scientific(False)
    ax.locator_params(nbins=6)
    if south:
        ax.invert_xaxis()
        ax.invert_yaxis()
    ax.set_xlabel("Y [m]" if south else "East [m]")
    ax.set_ylabel("X [m]" if south else "North [m]")


def error_ellipses(ax, t: Table, x: np.ndarray, y: np.ndarray, degrees: bool,
                   width: float = 0.0, share: float = SHARE, factor: float = 0.0,
                   color: str = style.ORANGE) -> str:
    """
    Draws the ellipses of the columns ellipse_a_m, ellipse_b_m, ellipse_azimuth_deg
    around the points, all enlarged by the same round factor.

    width is the extent of the whole plan [m], by default that of the points,
    share the part of it that the largest ellipse may take. A given factor is used as it is.
    Returns a description for the title, "" if there is nothing to draw.
    """
    major, minor = t["ellipse_a_m"], t["ellipse_b_m"]
    kx, ky = metres_per_unit(y, degrees)
    width = width or max(np.ptp(x) * kx, np.ptp(y) * ky)
    drawn = np.isfinite(major)              # fixed points have no ellipse
    largest = np.max(major[drawn], initial=0.0)
    if not largest > 0 or not width > 0:
        return ""
    ax.set_aspect(ky / kx, adjustable="datalim")
    factor = factor or round_down(share * width / largest)
    angle = np.linspace(0, 2 * np.pi, 100)
    for px, py, a, b, azimuth in zip(x[drawn], y[drawn], major[drawn], minor[drawn],
                                    np.radians(t["ellipse_azimuth_deg"][drawn])):
        u, v = factor * a * np.cos(angle), factor * b * np.sin(angle)
        ax.plot(px + (u * np.sin(azimuth) + v * np.cos(azimuth)) / kx,
                py + (u * np.cos(azimuth) - v * np.sin(azimuth)) / ky,
                color=color, lw=1.4)
    unit, label = length_unit(largest)
    size = f"{factor:,.0f}" if factor >= 1 else f"{factor:g}"
    return (f"{100 * t.scalar('confidence'):g} % error ellipses "
            f"(largest {largest / unit:.3g} {label})\nenlarged {size} times")
