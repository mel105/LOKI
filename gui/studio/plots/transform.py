"""
Plots of loki_transform, one or more for each CSV file it writes.

transform_[dataset]_points.csv:
    points       plan view and height of the converted points, with the error
                 ellipses enlarged when the accuracy is known
    accuracy     standard deviation of the converted coordinates
    frame_shift  change of the coordinates between two reference frames
    distortion   scale, area, angles and convergence of a map projection
transform_[dataset]_covariance.csv, for each simulated point:
    covariance_[n]   3 x 3 panel: histograms on the diagonal, error ellipses with
                     the Helmert curve below it, regression lines above it
"""

from __future__ import annotations

import math
from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.ticker import ScalarFormatter

from . import series, style
from .names import series_name, table_kind
from .table import Table

DEG = "\N{DEGREE SIGN}"
SIGMA = "\N{GREEK SMALL LETTER SIGMA}"
# Name and unit of the three coordinates of each system, the plan axes (x, y).
SYSTEMS = {
    "ecef": (("X [m]", "Y [m]", "Z [m]"), (0, 1)),
    "enu": (("East [m]", "North [m]", "Up [m]"), (0, 1)),
    "geod": ((f"Latitude [{DEG}]", f"Longitude [{DEG}]", "Height [m]"), (1, 0)),
    "sphere": ((f"Latitude [{DEG}]", f"Longitude [{DEG}]", "Radius [m]"), (1, 0)),
}
for _map in ("utm", "laea", "lcc"):
    SYSTEMS[_map] = (("Easting [m]", "Northing [m]", "Height [m]"), (0, 1))
SYSTEMS["jtsk"] = (("Y [m]", "X [m]", "Height [m]"), (0, 1))   # to the west and to the south
UNITS = ((1.0, "m"), (1e-2, "cm"), (1e-3, "mm"))
MAX_LABELS = 25
MAX_DRAWN = 2500            # samples drawn in one scatter plot, all are used in the numbers
ELLIPSE_SHARE = 0.07        # largest enlarged ellipse, share of the plan width


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("transform", csv_path)
    if table_kind("transform", csv_path) == "_covariance":
        t = Table(csv_path, ("point", "sample_m_1", "sample_m_2", "sample_m_3", "cov_point",
                             "cov_row", "cov_col", "cov_m2", "confidence"), "loki_transform")
        for p in np.unique(t["point"]).astype(int):
            yield f"covariance_{p}", covariance(name, t, p)
        return
    t = Table(csv_path, ("point", "out_1", "out_2", "out_3"), "loki_transform")
    yield "points", points(name, t)
    if "sigma_m_1" in t:
        yield "accuracy", accuracy(name, t)
    if "frame_shift_e_m" in t:
        yield "frame_shift", frame_shift(name, t)
    if "scale_max" in t:
        yield "distortion", distortion(name, t)


def _system(t: Table) -> Tuple[Tuple[str, str, str], Tuple[int, int]]:
    system = t.label("output_system").lower()
    if system == "jtsk" and not _west_south(t):
        system = "utm"                                     # easting and northing
    names, plan = SYSTEMS.get(system, (("1", "2", "3"), (0, 1)))
    if t.label("output_heights"):
        names = (*names[:2], f"Height {t.label('output_heights')} [m]")
    return names, plan


def _west_south(t: Table) -> bool:
    """Y and X of S-JTSK: the axes are drawn reversed to keep the north at the top."""
    return t.label("output_axes") == "yx"


def _change(t: Table) -> str:
    a, b = (t.label(f"{k}_projection") or t.label(f"{k}_system").upper()
            for k in ("input", "output"))
    return a if a == b else f"{a} converted to {b}"


def _unit(largest: float) -> Tuple[float, str]:
    """Unit in which the largest value is at least 1; micrometre values stay in mm."""
    return next((u for u in UNITS if largest >= u[0]), UNITS[-1])


def _full_numbers(ax) -> None:
    """Coordinates without an offset such as +4.07e6."""
    for axis in (ax.xaxis, ax.yaxis):
        fmt = ScalarFormatter(useOffset=False)
        fmt.set_scientific(False)
        axis.set_major_formatter(fmt)
    ax.locator_params(axis="x", nbins=5)


def _round_down(v: float) -> float:
    """1, 2 or 5 times a power of ten, not larger than v."""
    power = 10.0 ** math.floor(math.log10(v))
    return next(k * power for k in (5, 2, 1) if k * power <= v * (1 + 1e-9))


def points(name: str, t: Table) -> Figure:
    names, (i, j) = _system(t)
    xyz = [t[f"out_{k}"] for k in (1, 2, 3)]
    n = len(xyz[0])
    fig = style.figure(f"Coordinates: {name}", f"{series.plural(n, 'point')}, {_change(t)}", 5.2)
    a, b = fig.subplots(1, 2, width_ratios=(1.4, 1))
    size = 7 if n < 200 else 3
    a.plot(xyz[i], xyz[j], ls="none", marker="o", ms=min(size, 5) if "ellipse_a_m" in t else size,
           mfc=style.BLUE, mec="white", mew=0.6, zorder=3)
    ids = [f"{p:.0f}" for p in t["point"]]
    if n <= MAX_LABELS:
        for p, x, y in zip(ids, xyz[i], xyz[j]):
            a.annotate(p, (x, y), xytext=(6, 5), textcoords="offset points", fontsize=9)
    a.margins(0.15)
    a.set_title("Plan view")
    a.set_xlabel(names[i])
    a.set_ylabel(names[j])
    _full_numbers(a)
    if "ellipse_a_m" in t and n > 1 and n <= 200:
        _ellipses(a, t, xyz[i], xyz[j])
    if _west_south(t):
        a.invert_xaxis()
        a.invert_yaxis()
    b.plot(np.arange(1, n + 1), xyz[2], ls="none", marker="o", ms=size,
           mfc=style.BLUE, mec="white", mew=0.6)
    b.set_title(names[2])
    b.set_xlabel("Point")
    b.margins(0.12)
    _full_numbers(b)
    if n <= MAX_LABELS:
        b.set_xticks(np.arange(1, n + 1), ids)
    return fig


def _ellipses(ax, t: Table, x: np.ndarray, y: np.ndarray) -> None:
    """Horizontal error ellipses, all enlarged by the same round factor."""
    major, minor = t["ellipse_a_m"], t["ellipse_b_m"]
    if t.label("output_system").lower() not in ("geod", "sphere"):
        kx = ky = 1.0
    else:                                                  # metres in one degree
        ky = math.radians(6371008.8)
        kx = ky * max(1e-3, math.cos(math.radians(float(np.mean(y)))))
    width = max(np.ptp(x) * kx, np.ptp(y) * ky)
    if not major.max() > 0 or not width > 0:
        return
    ax.set_aspect(ky / kx, adjustable="datalim")
    factor = _round_down(ELLIPSE_SHARE * width / major.max())
    angle = np.linspace(0, 2 * np.pi, 100)
    for px, py, a, b, azimuth in zip(x, y, major, minor, np.radians(t["ellipse_azimuth_deg"])):
        u, v = factor * a * np.cos(angle), factor * b * np.sin(angle)
        ax.plot(px + (u * np.sin(azimuth) + v * np.cos(azimuth)) / kx,
                py + (u * np.cos(azimuth) - v * np.sin(azimuth)) / ky,
                color=style.ORANGE, lw=1.4)
    unit, label = _unit(major.max())
    ax.set_title(f"Plan view, {100 * t.scalar('confidence'):g} % error ellipses "
                 f"(largest {major.max() / unit:.3g} {label})\nenlarged {factor:,.0f} times",
                 fontsize=10)


def accuracy(name: str, t: Table) -> Figure:
    names, _ = _system(t)
    s = np.array([t[f"sigma_m_{k}"] for k in (1, 2, 3)])
    n = s.shape[1]
    unit, label = _unit(float(s.max()))
    fig = style.figure(f"Accuracy of the coordinates: {name}",
                       f"Standard deviation propagated with the Jacobian, {_change(t)}", 4.0)
    for k, ax in enumerate(fig.subplots(1, 3, sharey=True)):
        ax.bar(np.arange(1, n + 1), s[k] / unit, width=0.65, color=style.BLUE)
        ax.set_title(names[k].split(" [")[0])
        ax.set_xlabel("Point")
        ax.grid(axis="x", visible=False)
        ax.set_xlim(0.4, max(n, 2) + 0.6)
        if n <= 12:
            ax.set_xticks(np.arange(1, n + 1), [f"{p:.0f}" for p in t["point"]])
        if k == 0:
            ax.set_ylabel(f"Standard deviation [{label}]")
    return fig


def frame_shift(name: str, t: Table) -> Figure:
    """Output minus input coordinates of the same point in two reference frames."""
    d = np.array([t[f"frame_shift_{k}_m"] for k in "enu"])
    n = d.shape[1]
    unit, label = _unit(float(np.abs(d).max()))
    frames = [f"{t.label(f'{k}_frame')} at {t.scalar(f'{k}_epoch'):g}" for k in ("input", "output")]
    fig = style.figure(f"Change of the reference frame: {name}",
                       f"{frames[1]} minus {frames[0]}, {series.plural(n, 'point')}", 4.0)
    for k, ax in enumerate(fig.subplots(1, 3)):
        v = d[k] / unit
        ax.plot(np.arange(1, n + 1), v, ls="none", marker="o", ms=7 if n < 200 else 3,
                mfc=style.BLUE, mec="white", mew=0.6)
        ax.set_title(("East", "North", "Up")[k])
        ax.set_xlabel("Point")
        ax.margins(0.08, 0.15)
        _full_numbers(ax)
        if n <= 12:
            ax.set_xticks(np.arange(1, n + 1), [f"{p:.0f}" for p in t["point"]])
        if k == 0:
            ax.set_ylabel(f"Difference [{label}]")
    return fig


def distortion(name: str, t: Table) -> Figure:
    """Distortion of the map at each point; 1 ppm is 1 mm per km."""
    ppm = {k: (t[k] - 1) * 1e6 for k in ("scale_max", "scale_min", "area_scale", "height_factor")}
    n = len(ppm["scale_max"])
    conformal = np.allclose(ppm["scale_max"], ppm["scale_min"], atol=1e-3)
    fig = style.figure(f"Map distortion: {name}",
                       f"{_change(t)}, {series.plural(n, 'point')}, 1 ppm = 1 mm per km", 7.2)
    axes = fig.subplots(2, 2, sharex=True).flat
    # One entry for each panel: title, unit and the lines in it.
    length = ([("in all directions", ppm["scale_max"], style.BLUE)] if conformal else
              [("largest", ppm["scale_max"], style.BLUE), ("smallest", ppm["scale_min"], style.ORANGE)])
    panels = (("Length on the map", "ppm", length + [("effect of the height",
                                                      ppm["height_factor"], style.INK_SOFT)]),
              ("Area", "ppm", [("", ppm["area_scale"], style.BLUE)]),
              ("Largest change of an angle", "arcsec",
               [("", t["angular_distortion_deg"] * 3600, style.BLUE)]),
              ("Meridian convergence", DEG, [("", t["convergence_deg"], style.BLUE)]))
    x = np.arange(1, n + 1)
    for ax, (title, unit, lines) in zip(axes, panels):
        ax.axhline(0, color=style.INK_SOFT, lw=0.8)
        for label, v, color in lines:
            v = np.where(np.abs(v) < 1e-9, 0.0, v)         # rounding noise of an exact zero
            ax.plot(x, v, ls="none", marker="o", ms=7 if n < 200 else 3, mfc=color, mec="white",
                    mew=0.6, label=label)
            if not np.any(v):
                ax.set_ylim(-1, 1)
        ax.set_title(f"{title} [{unit}]")
        ax.margins(0.08, 0.15)
        _full_numbers(ax)
        if len(lines) > 1:
            ax.legend(loc="best", fontsize=9)
        if n <= MAX_LABELS:
            ax.set_xticks(x, [f"{p:.0f}" for p in t["point"]])
        if ax.get_subplotspec().is_last_row():
            ax.set_xlabel("Point")
    return fig


def _covariance_of(t: Table, point: int) -> np.ndarray:
    row = t["cov_point"] == point
    size = int(t["cov_row"].max())
    cov = np.zeros((size, size))
    cov[t["cov_row"][row].astype(int) - 1, t["cov_col"][row].astype(int) - 1] = t["cov_m2"][row]
    return cov[:3, :3]


def helmert_curve(cov: np.ndarray, scale: float, angle: np.ndarray) -> Tuple[np.ndarray, np.ndarray]:
    """Curve whose radius is scale times the standard deviation in that direction."""
    c, s = np.cos(angle), np.sin(angle)
    r = scale * np.sqrt(np.maximum(cov[0, 0] * c * c + 2 * cov[0, 1] * s * c + cov[1, 1] * s * s, 0))
    return r * c, r * s


def covariance(name: str, t: Table, point: int) -> Figure:
    """Propagated covariance (lines) against the simulated coordinates (dots, bars)."""
    names, _ = _system(t)
    names = [n.split(" [")[0] for n in names]
    mine = t["point"] == point
    d = np.column_stack([t[f"sample_m_{k}"][mine] for k in (1, 2, 3)])
    cov = _covariance_of(t, point)
    simulated = np.cov(d, rowvar=False)
    sigma = np.sqrt(np.diag(cov))
    unit, label = _unit(float(sigma.max()))
    d, cov, simulated, sigma = d / unit, cov / unit ** 2, simulated / unit ** 2, sigma / unit
    p = t.scalar("confidence")
    scale = math.sqrt(-2 * math.log(1 - p))
    limit = 1.25 * max(scale, 3.0) * sigma.max()      # one scale: the ellipses can be compared

    fig = style.figure(f"Covariance matrix: {name}, point {point}",
                       f"{len(d):,} simulated coordinates, {_change(t)}, differences from the "
                       f"converted point in {label}", 11.6)
    axes = fig.subplots(3, 3)
    draw = d[:: max(1, math.ceil(len(d) / MAX_DRAWN))]
    for r in range(3):
        for c in range(3):
            ax = axes[r, c]
            ax.set_xlim(-limit, limit)
            if r == c:
                _histogram(ax, d[:, r], sigma[r], names[r], label, limit)
            else:
                ax.plot(draw[:, c], draw[:, r], ls="none", marker="o", ms=1.8, color=style.RAW,
                        mew=0, alpha=0.7, rasterized=True)
                ax.set_ylim(-limit, limit)
                ax.set_aspect("equal")
                sub, sim = (m[np.ix_((c, r), (c, r))] for m in (cov, simulated))
                if r > c:
                    _curves(ax, sub, sim, scale)
                    ax.set_title(f"Covariance {sub[0, 1]:.3g} {label}\N{SUPERSCRIPT TWO}")
                else:
                    _regression(ax, sub, sim, limit)
            if r == 2:
                ax.set_xlabel(f"{names[c]} [{label}]")
            if c == 0 and r > 0:
                ax.set_ylabel(f"{names[r]} [{label}]")
    for ax in axes.flat:
        ax.set_title(style.minus(ax.get_title(loc="left")), fontsize=10)
    handles, labels = (a + b for a, b in zip(axes[1, 0].get_legend_handles_labels(),
                                             axes[0, 1].get_legend_handles_labels()))
    fig.legend(handles, labels, loc="outside lower center", ncols=len(handles),
               title=f"Ellipses and curves at {100 * p:g} %", title_fontsize=9)
    return fig


def _histogram(ax, v: np.ndarray, sigma: float, name: str, label: str, limit: float) -> None:
    std = float(np.std(v, ddof=1))
    ax.set_title(f"{name}: {SIGMA} {sigma:.3g} {label}, simulated {std:.3g}")
    ax.set_box_aspect(1)
    ax.set_yticks([])
    ax.spines["left"].set_visible(False)
    if not sigma > 0:                                  # an exact coordinate has no spread
        return
    ax.hist(v, bins=np.linspace(-4 * sigma, 4 * sigma, 41), density=True, color=style.RAW,
            edgecolor="white", linewidth=0.4)
    x = np.linspace(-limit, limit, 400)
    ax.plot(x, np.exp(-0.5 * (x / sigma) ** 2) / (sigma * math.sqrt(2 * math.pi)),
            color=style.BLUE_DARK, lw=1.8)


def _curves(ax, cov: np.ndarray, simulated: np.ndarray, scale: float) -> None:
    angle = np.linspace(0, 2 * np.pi, 361)
    for m, color, ls, lw, what in (
            (cov, style.BLUE_DARK, "-", 2.0, "propagated error ellipse"),
            (simulated, "#00b894", (0, (4, 3)), 1.6, "simulated error ellipse")):
        w, v = np.linalg.eigh(m)
        e = v @ (scale * np.sqrt(np.maximum(w, 0))[:, None]
                 * np.vstack((np.cos(angle), np.sin(angle))))
        ax.plot(e[0], e[1], color=color, ls=ls, lw=lw, label=what)
    ax.plot(*helmert_curve(cov, scale, angle), color=style.ORANGE, lw=1.4, label="Helmert curve")


def _regression(ax, cov: np.ndarray, simulated: np.ndarray, limit: float) -> None:
    def corr(m: np.ndarray) -> float:
        d = math.sqrt(m[0, 0] * m[1, 1])
        return m[0, 1] / d if d > 0 else 0.0
    if cov[0, 0] > 0:
        slope = cov[0, 1] / cov[0, 0]
        x = np.array((-limit, limit))
        ax.plot(x, slope * x, color=style.INK, lw=1.2, label="regression line")
    ax.set_title(f"r = {corr(cov):.3f}, simulated {corr(simulated):.3f}")
