"""
Plots of loki_gnss, one group for each CSV file it writes (gnss_[station]_[table].csv).

Observations:
    satcount        satcount        tracked satellites by constellation
    sky             skyplot, elevation
SPP and PPP ([method] is spp or ppp):
    epochs          [method]_solution     receiver clock, satellites, DOP or troposphere
    errors          [method]_position     position errors in time
                    [method]_scatter      horizontal position errors
    satellites      [method]_residuals    residuals in time and by satellite
                    ppp_satellites        when each satellite was used
    spp_isb         spp_isb               inter-system biases
Kinematic PPP:
    ppp_trajectory  trajectory, motion
"""

from __future__ import annotations

from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.collections import LineCollection
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table

PROGRAM = "loki_gnss"
# Colour and name of each constellation, the same in every plot.
SYSTEMS = {
    "G": ("GPS", style.CATEGORICAL[0]), "E": ("Galileo", style.CATEGORICAL[1]),
    "R": ("GLONASS", style.CATEGORICAL[2]), "C": ("BeiDou", style.CATEGORICAL[4]),
    "J": ("QZSS", style.CATEGORICAL[6]), "S": ("SBAS", style.CATEGORICAL[7]),
}
MAX_GAP_FACTOR = 3              # longer pauses than this many steps break a line
SKY_GAP_DAYS = 0.02             # a satellite that comes back later is a new pass
MIN_SATELLITES = 3              # e.g. a single QZSS satellite gets no panel
CENTIMETRES = 0.5               # errors below this are shown in cm


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("gnss", csv_path)
    kind = table_kind("gnss", csv_path)
    if kind == "_satcount":
        yield "satcount", satcount(name, Table(csv_path, ("mjd", "gps", "galileo"), PROGRAM))
    elif kind == "_sky":
        t = Table(csv_path, ("mjd", "satellite", "elevation_deg", "azimuth_deg"), PROGRAM)
        yield "skyplot", skyplot(name, t)
        yield "elevation", elevation(name, t)
    elif kind == "_spp_isb":
        yield "spp_isb", isb(name, Table(csv_path, ("mjd",), PROGRAM))
    elif kind == "_ppp_trajectory":
        t = Table(csv_path, ("mjd", "e_m", "n_m", "u_m", "speed_kmh", "sigma_e_m",
                             "sigma_n_m", "sigma_u_m"), PROGRAM)
        yield "trajectory", trajectory(name, t)
        yield "motion", motion(name, t)
    elif kind.endswith("_epochs"):
        yield f"{kind[1:4]}_solution", solution(name, kind[1:4], Table(
            csv_path, ("mjd", "n_sats"), PROGRAM))
    elif kind.endswith("_errors"):
        t = Table(csv_path, ("mjd", "e_m", "n_m", "u_m", "relative_to"), PROGRAM)
        yield f"{kind[1:4]}_position", position(name, kind[1:4], t)
        yield f"{kind[1:4]}_scatter", scatter(name, kind[1:4], t)
    else:
        t = Table(csv_path, ("mjd", "satellite", "code_m"), PROGRAM)
        yield f"{kind[1:4]}_residuals", residuals(name, kind[1:4], t)
        if kind == "_ppp_satellites":
            yield "ppp_satellites", used_satellites(name, t)


def _broken(mjd: np.ndarray, *columns: np.ndarray) -> Tuple[np.ndarray, List[np.ndarray]]:
    """Date and columns with a missing value in every gap, so lines stop there."""
    if len(mjd) < 3:
        return style.mjd_to_date(mjd), list(columns)
    step = np.diff(mjd)
    at = np.flatnonzero(step > MAX_GAP_FACTOR * np.median(step)) + 1
    return (style.mjd_to_date(np.insert(mjd, at, mjd[at])),
            [np.insert(c, at, np.nan) for c in columns])


def _by_system(satellite: List[str]) -> Dict[str, np.ndarray]:
    first = np.array([s[:1] for s in satellite])
    return {c: first == c for c in SYSTEMS if (first == c).any()}


def _on_sky(satellite: List[str]) -> Dict[str, np.ndarray]:
    """Constellations with enough satellites for a panel of their own."""
    groups = _by_system(satellite)
    names = set(satellite)
    large = {c: w for c, w in groups.items()
             if sum(s[:1] == c for s in names) >= MIN_SATELLITES}
    return large or groups


def satcount(name: str, t: Table) -> Figure:
    keys = [(k, n, c) for k, (n, c) in zip(("gps", "galileo", "glonass", "beidou"),
                                           SYSTEMS.values()) if k in t and t[k].any()]
    total = np.sum([t[k] for k, _, _ in keys], axis=0)
    date, columns = _broken(t["mjd"], *[t[k] for k, _, _ in keys])
    fig, axes = series.stack(f"Tracked satellites: {name}",
                             f"{series.span(date)}, {len(total):,} epochs, {total.min():.0f} to "
                             f"{total.max():.0f} satellites together, mean {total.mean():.1f}",
                             len(keys), 1.4 + 1.5 * len(keys))
    top = max(float(t[k].max()) for k, _, _ in keys) + 1
    for ax, (_, what, color), y in zip(axes, keys, columns):
        ax.plot(date, y, color=color, lw=1.2, drawstyle="steps-post")
        ax.set_ylim(0, top)
        ax.set_title(what)
        ax.set_ylabel("Satellites")
    series.finish_time(axes, date)
    return fig


def skyplot(name: str, t: Table) -> Figure:
    sat = t.text("satellite")
    names = np.array(sat)
    r = 90 - t["elevation_deg"]
    az = np.radians(t["azimuth_deg"])
    x, y, mjd = r * np.sin(az), r * np.cos(az), t["mjd"]
    groups = _on_sky(sat)
    cols = min(2, len(groups))
    rows = (len(groups) + cols - 1) // cols
    fig = style.figure(f"Satellites on the sky: {name}",
                       f"{series.span(style.mjd_to_date(mjd))}. Centre = straight above the "
                       "antenna, edge = horizon", 0.8 + (8.0 if cols == 1 else 5.3 * rows))
    axes = fig.subplots(rows, cols, squeeze=False).ravel()
    for ax, (c, w) in zip(axes, groups.items()):
        what, color = SYSTEMS[c]
        _sky_grid(ax)
        prns = np.unique(names[w])
        placed: List[Tuple[float, float]] = []
        for prn in prns:
            i = np.flatnonzero(names == prn)
            cut = np.flatnonzero(np.diff(mjd[i]) > SKY_GAP_DAYS) + 1
            ax.plot(np.insert(x[i], cut, np.nan), np.insert(y[i], cut, np.nan), color=color,
                    lw=1.3)
            m = max(i, key=lambda k: min((np.hypot(x[k] - a, y[k] - b) for a, b in placed),
                                         default=-abs(r[k] - 45)))
            placed.append((x[m], y[m]))
            ax.text(x[m], y[m], prn, fontsize=7.5, ha="center", va="center",
                    bbox={"boxstyle": "round,pad=0.12", "fc": "white", "ec": "none",
                          "alpha": 0.85})
        ax.set_title(f"{what}, {series.plural(len(prns), 'satellite')}")
    for ax in axes[len(groups):]:
        ax.set_visible(False)
    return fig


def _sky_grid(ax) -> None:
    angle = np.linspace(0, 2 * np.pi, 361)
    for el in (0, 30, 60):
        ax.plot((90 - el) * np.sin(angle), (90 - el) * np.cos(angle), color="#d5d5dc",
                lw=1.2 if el == 0 else 0.8)
        ax.text(0, 90 - el - 2, f"{el}\N{DEGREE SIGN}", ha="center", va="top", fontsize=8.5,
                color=style.INK_SOFT)
    for a, what in ((0, "N"), (45, ""), (90, "E"), (135, ""), (180, "S"), (225, ""), (270, "W"),
                    (315, "")):
        s, c = np.sin(np.radians(a)), np.cos(np.radians(a))
        ax.plot([0, 90 * s], [0, 90 * c], color="#e6e6eb", lw=0.7)
        ax.text(97 * s, 97 * c, what, ha="center", va="center", fontweight="bold")
    ax.set_aspect("equal")
    ax.set_xlim(-101, 101)
    ax.set_ylim(-101, 101)
    ax.axis("off")


def elevation(name: str, t: Table) -> Figure:
    sat = t.text("satellite")
    names = np.array(sat)
    mjd, el = t["mjd"], t["elevation_deg"]
    date = style.mjd_to_date(mjd)
    groups = _on_sky(sat)
    fig, axes = series.stack(f"Satellite elevation: {name}",
                             f"{series.span(date)}. Each line is one satellite, 90\N{DEGREE SIGN}"
                             " is straight above the antenna", len(groups),
                             1.2 + 2.1 * len(groups))
    for ax, (c, w) in zip(axes, groups.items()):
        what, color = SYSTEMS[c]
        for prn in np.unique(names[w]):
            i = np.flatnonzero(names == prn)
            cut = np.flatnonzero(np.diff(mjd[i]) > SKY_GAP_DAYS) + 1
            ax.plot(np.insert(date[i], cut, date[i][cut] if len(cut) else []),
                    np.insert(el[i], cut, np.nan), color=color, lw=1.1)
        ax.set_ylim(0, 92)
        ax.set_yticks([0, 30, 60, 90])
        ax.set_title(what)
        ax.set_ylabel("Elevation [\N{DEGREE SIGN}]")
    series.finish_time(axes, date)
    return fig


def isb(name: str, t: Table) -> Figure:
    keys = [n for n in t.names if n != "mjd"]
    date, columns = _broken(t["mjd"], *[t[k] for k in keys])
    fig, axes = series.stack(f"Inter-system bias: {name}",
                             "Difference of the receiver clock between GPS and another system",
                             len(keys), 1.6 + 2.0 * len(keys))
    for ax, k, y in zip(axes, keys, columns):
        ax.plot(date, y, color=style.BLUE, lw=1.1)
        ax.set_title(f"{k}, median {np.nanmedian(y):.2f} m".replace("-", "\N{MINUS SIGN}"))
        ax.set_ylabel("Bias [m]")
    series.finish_time(axes, date)
    return fig


def solution(name: str, method: str, t: Table) -> Figure:
    rows = [("clk_us", "Receiver clock", "Offset [\N{MICRO SIGN}s]"),
            ("pdop", "PDOP (lower = better geometry)", "PDOP"),
            ("ztd_total_m", "Delay of the signal in the troposphere (zenith)", "Delay [m]"),
            ("n_sats", "Used satellites", "Satellites")]
    rows = [r for r in rows if r[0] in t and np.isfinite(t[r[0]]).any()]
    date, columns = _broken(t["mjd"], *[t[k] for k, _, _ in rows])
    fig, axes = series.stack(f"{method.upper()} solution: {name}",
                             f"{series.span(date)}, {len(t['mjd']):,} epochs", len(rows),
                             1.2 + 1.9 * len(rows))
    for ax, (key, title, unit), y in zip(axes, rows, columns):
        ax.plot(date, y, color=style.BLUE, lw=1.2)
        ax.set_title(title)
        ax.set_ylabel(unit)
        if key in ("n_sats", "pdop"):
            ax.set_ylim(0, 1.12 * np.nanmax(y))
        ax.ticklabel_format(axis="y", useOffset=False)
    series.finish_time(axes, date)
    return fig


def _settled(t: Table) -> np.ndarray:
    """Epochs after the solution settled; all of them without that column."""
    n = len(t["mjd"])
    ok = t["converged"] > 0 if "converged" in t else np.ones(n, dtype=bool)
    return ok if ok.any() else np.ones(n, dtype=bool)


def _scale(t: Table, ok: np.ndarray) -> Tuple[str, float]:
    e = np.concatenate([np.abs(t[k][ok]) for k in ("e_m", "n_m", "u_m")])
    return ("cm", 100.0) if np.percentile(e, 95) < CENTIMETRES else ("m", 1.0)


def position(name: str, method: str, t: Table) -> Figure:
    ok = _settled(t)
    unit, size = _scale(t, ok)
    enu = [size * t[k] for k in ("e_m", "n_m", "u_m")]
    rms = float(np.sqrt(np.mean(np.sum([v[ok] ** 2 for v in enu], axis=0))))
    after = " after convergence" if not ok.all() else ""
    fig, axes = series.stack(f"{method.upper()} position: {name}",
                             f"Difference from the {_origin(t)}, 3D RMS{after} {rms:.3g} {unit}",
                             3, 7.0)
    # Common scale of the settled part; the start can be hundreds of times larger.
    top = 1.15 * max(float(np.percentile(np.abs(v[ok]), 99.8)) for v in enu)
    for ax, v, s, what in zip(axes, enu, ("sigma_e_m", "sigma_n_m", "sigma_u_m"),
                              ("East", "North", "Up")):
        if s in t:
            date, (y, sigma) = _broken(t["mjd"], v, size * t[s])
            ax.fill_between(date, y - 2 * sigma, y + 2 * sigma, color=style.BAND, lw=0,
                            label="2 standard deviations")
        else:
            date, (y,) = _broken(t["mjd"], v)
        ax.plot(date, y, color=style.BLUE, lw=1.1, label="difference")
        series.zero_line(ax)
        ax.set_ylim(-top, top)
        ax.set_title(f"{what}, mean {np.mean(v[ok]):.2g} {unit}, standard deviation "
                     f"{np.std(v[ok]):.2g} {unit}".replace("-", "\N{MINUS SIGN}"))
        ax.set_ylabel(f"[{unit}]")
        if s in t and ax is axes[0]:
            style.legend_above(ax, 2)
    series.finish_time(axes, date)
    return fig


def _origin(t: Table) -> str:
    what = t.label("relative_to", "reference position")
    return what if what in ("reference position", "mean position") else f"reference ({what})"


def scatter(name: str, method: str, t: Table) -> Figure:
    ok = _settled(t)
    unit, size = _scale(t, ok)
    e, n = size * t["e_m"][ok], size * t["n_m"][ok]
    d = np.hypot(e, n)
    r50, r95 = np.percentile(d, (50, 95))
    fig = style.figure(f"{method.upper()} horizontal position: {name}",
                       f"Difference from the {_origin(t)}. Half of the {len(d):,} epochs within "
                       f"{r50:.2g} {unit}, 95 % within {r95:.2g} {unit}", 7.4)
    ax = fig.subplots()
    ax.axhline(0, color=style.INK_SOFT, lw=0.9)
    ax.axvline(0, color=style.INK_SOFT, lw=0.9)
    ax.plot(e, n, ls="none", marker="o", ms=2.6, color="#6aabf1", mew=0, alpha=0.6,
            rasterized=True)
    angle = np.linspace(0, 2 * np.pi, 200)
    for r, ls in ((r50, "-"), (r95, (0, (4, 3)))):
        ax.plot(r * np.cos(angle), r * np.sin(angle), color=style.ORANGE, lw=1.8, ls=ls,
                label=f"{'50' if r is r50 else '95'} % of the epochs")
    top = 1.1 * np.percentile(d, 99.5)
    ax.set_xlim(-top, top)
    ax.set_ylim(-top, top)
    ax.set_aspect("equal")
    ax.set_xlabel(f"East [{unit}]")
    ax.set_ylabel(f"North [{unit}]")
    style.legend_above(ax, 2)
    return fig


def residuals(name: str, method: str, t: Table) -> Figure:
    sat = t.text("satellite")
    names = np.array(sat)
    prns = np.unique(names)
    groups = _by_system(sat)
    kinds = [("code_m", "Code residuals", "m", 1.0)]
    if "phase_m" in t and np.isfinite(t["phase_m"]).any():
        kinds.append(("phase_m", "Carrier phase residuals", "mm", 1000.0))
    date = style.mjd_to_date(t["mjd"])
    rms = ", ".join(f"{title.lower().split(' res')[0]} {size * np.sqrt(np.nanmean(t[k] ** 2)):.3g}"
                    f" {unit}" for k, title, unit, size in kinds)
    fig = style.figure(f"{method.upper()} residuals: {name}",
                       f"{len(prns)} satellites, RMS: {rms}", 1.0 + 3.9 * len(kinds))
    axes = fig.subplots(2 * len(kinds), 1)
    for k, (key, title, unit, size) in enumerate(kinds):
        a, b = axes[2 * k], axes[2 * k + 1]
        v = size * t[key]
        top = 1.2 * float(np.nanpercentile(np.abs(v), 99.5)) or 1.0
        for c, w in groups.items():
            what, color = SYSTEMS[c]
            a.plot(date[w], v[w], ls="none", marker="o", ms=1.4, color=color, mew=0, alpha=0.6,
                   label=what, rasterized=True)
        series.zero_line(a)
        a.set_ylim(-top, top)
        a.set_xlim(date[0], date[-1])
        a.set_title(f"{title} in time")
        a.set_ylabel(f"[{unit}]")
        style.date_axis(a)
        style.legend_above(a, 4)
        for handle in a.get_legend().legend_handles:
            handle.set_markersize(6)
            handle.set_alpha(1)
        each = [np.sqrt(np.nanmean(v[names == p] ** 2)) if np.isfinite(v[names == p]).any()
                else np.nan for p in prns]
        b.bar(np.arange(len(prns)), each, width=0.72,
              color=[SYSTEMS.get(p[0], ("", style.RAW))[1] for p in prns])
        b.set_xticks(np.arange(len(prns)), prns, rotation=90 if len(prns) > 26 else 0, fontsize=8)
        b.set_xlim(-0.7, len(prns) - 0.3)
        b.grid(axis="x", visible=False)
        b.set_title("RMS of each satellite")
        b.set_ylabel(f"[{unit}]")
    return fig


def used_satellites(name: str, t: Table) -> Figure:
    names, mjd = np.array(t.text("satellite")), t["mjd"]
    prns = np.unique(names)
    epochs = np.unique(mjd)
    step = float(np.median(np.diff(epochs))) if len(epochs) > 1 else 1 / 86400
    fig = style.figure(f"Used satellites: {name}",
                       "Each line is a time without interruption, a dot starts a new phase "
                       "ambiguity", 1.4 + 0.2 * len(prns))
    ax = fig.subplots()
    for row, prn in enumerate(prns):
        color = SYSTEMS.get(prn[0], ("", style.RAW))[1]
        m = mjd[names == prn]
        cut = np.flatnonzero(np.diff(m) > 1.8 * step) + 1
        for part in np.split(m, cut):
            d = style.mjd_to_date(part[[0, -1]])
            ax.plot(d, [row, row], color=color, lw=3, solid_capstyle="butt")
            ax.plot(d[:1], [row], marker="o", ms=4.5, mfc=color, mec="white", mew=0.7)
    date = style.mjd_to_date(epochs)
    ax.set_xlim(date[0], date[-1])
    ax.set_yticks(np.arange(len(prns)), prns, fontsize=8)
    ax.set_ylim(len(prns) - 0.4, -0.6)
    ax.grid(axis="y", visible=False)
    for c in _by_system(list(prns)):
        ax.plot([], [], color=SYSTEMS[c][1], lw=3, label=SYSTEMS[c][0])
    style.legend_above(ax, 4)
    style.date_axis(ax)
    return fig


def trajectory(name: str, t: Table) -> Figure:
    e, n, speed = t["e_m"], t["n_m"], t["speed_kmh"]
    sigma = np.sqrt(t["sigma_e_m"] ** 2 + t["sigma_n_m"] ** 2 + t["sigma_u_m"] ** 2)
    unit, size = ("km", 1000.0) if max(np.ptp(e), np.ptp(n)) > 3000 else ("m", 1.0)
    e, n = e / size, n / size
    mjd = t["mjd"]
    step = np.diff(mjd)
    whole = step <= MAX_GAP_FACTOR * np.median(step) if len(step) else step
    segments = np.stack((np.column_stack((e[:-1], n[:-1])), np.column_stack((e[1:], n[1:]))),
                        axis=1)[whole.astype(bool)]
    length = np.sum(np.hypot(np.diff(e), np.diff(n))[whole.astype(bool)])
    fig = style.figure(f"Trajectory: {name}",
                       f"{series.span(style.mjd_to_date(mjd))}, {length:.4g} {unit}, median 3D "
                       f"standard deviation {100 * np.nanmedian(sigma):.2g} cm", 6.4)
    axes = fig.subplots(1, 2)
    for ax, value, what, top in ((axes[0], speed, "Speed [km/h]", np.nanmax(speed)),
                                 (axes[1], 100 * sigma, "3D standard deviation [cm]",
                                  np.nanpercentile(100 * sigma, 98))):
        lines = LineCollection(segments, cmap=_TRACK, lw=3, capstyle="round")
        lines.set_array(value[1:][whole.astype(bool)])
        lines.set_clim(0, max(float(top), 1e-9))
        ax.add_collection(lines)
        ax.plot(e[0], n[0], marker="o", ms=9, mfc=style.ORANGE, mec="white", mew=1.2, ls="none",
                label="start")
        ax.autoscale()
        ax.margins(0.06)
        ax.set_aspect("equal", adjustable="datalim")
        ax.set_xlabel(f"East [{unit}]")
        ax.set_ylabel(f"North [{unit}]")
        ax.set_title(what)
        style.colorbar(fig, lines, ax, "")
    return fig


def motion(name: str, t: Table) -> Figure:
    sigma = 100 * np.sqrt(t["sigma_e_m"] ** 2 + t["sigma_n_m"] ** 2 + t["sigma_u_m"] ** 2)
    rows = [("Speed", "[km/h]", t["speed_kmh"]), ("Height above the start", "[m]", t["u_m"]),
            ("3D standard deviation of the position", "[cm]", sigma)]
    if "n_sats" in t:
        rows.append(("Used satellites", "Satellites", t["n_sats"]))
    date, columns = _broken(t["mjd"], *[y for _, _, y in rows])
    fig, axes = series.stack(f"Motion: {name}",
                             f"{series.span(date)}, {len(t['mjd']):,} epochs, highest speed "
                             f"{np.nanmax(t['speed_kmh']):.1f} km/h", len(rows),
                             1.2 + 1.7 * len(rows))
    for ax, (what, unit, _), y in zip(axes, rows, columns):
        ax.plot(date, y, color=style.BLUE, lw=1.1)
        ax.set_title(what)
        ax.set_ylabel(unit)
    axes[0].set_ylim(bottom=0)
    # The filter starts and ends with large values that would hide the rest.
    axes[2].set_ylim(0, 1.3 * float(np.nanpercentile(sigma, 98)))
    if len(axes) > 3:
        axes[3].set_ylim(bottom=0)
    series.finish_time(axes, date)
    return fig


# The lightest steps of the sequential scale would vanish on the white background.
_TRACK = style.LinearSegmentedColormap.from_list(
    "loki_track", ["#9dc8f7", "#519ced", style.BLUE, "#1757ac", "#0a2a57"])
