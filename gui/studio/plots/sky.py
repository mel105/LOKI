"""
Plots of loki_sky.

sky_[dataset]_days.csv:
    daylight      day, twilight and night of every date in local time
    day_length    length of the days, elevation of the Sun at noon and the equation of time
sky_[dataset]_paths.csv:
    sun_paths     paths of the Sun over the horizon during the year, with lines of hours
sky_[dataset]_sun.csv:
    sun_position  the Sun on the sky, its elevation and azimuth in time
sky_[dataset]_ut1.csv:
    ut1           difference between UT1 and UTC since 1972
sky_[dataset]_azimuth.csv:
    target        azimuth of the target from every sight of the Sun and the result
sky_[dataset]_position.csv:
    position      lines of position, the resulting place with its error ellipse
    sights        corrections of the measured elevations
"""

from __future__ import annotations

import os
from typing import Iterator, List, Tuple

import numpy as np
from matplotlib.colors import ListedColormap
from matplotlib.figure import Figure
from matplotlib.lines import Line2D
from matplotlib.patches import Ellipse, Patch

from . import style
from .names import PLOTTERS
from .table import Table

PROGRAM = "loki_sky"
DAY = "#fdf1cf"
LIGHT = ("#0e3d7e", "#1f5fae", "#5e9fe3", "#b5d4f5", DAY)      # night ... day
LIGHT_NAMES = ("Night", "Astronomical twilight", "Nautical twilight", "Civil twilight", "Day")
BEGINS = (("astronomical_dawn_h", "astronomical_dusk_h", -18.0), ("nautical_dawn_h", "nautical_dusk_h", -12.0),
          ("civil_dawn_h", "civil_dusk_h", -6.0), ("sunrise_h", "sunset_h", 0.0))
ROWS_PER_HOUR = 30
HALF_DAY = 12.1         # [h], a little more, noon is not at the same time every day
MAX_LABELS = 12         # points on the sky with the time
LABEL_WIDTH, LABEL_HEIGHT = 40.0, 7.0    # of a label on the sky [deg]
METRES_PER_ARCSEC = 30.9      # on the surface of the Earth
CHI2_95 = 5.991                # chi-square, 2 degrees of freedom
COMPASS = ("N", "NE", "E", "SE", "S", "SW", "W", "NW")


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    names = PLOTTERS["sky"]
    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name, suffix = names.series_name(stem).replace("_", " "), names.suffix(stem)
    if suffix == "_days":
        t = Table(csv_path, ("date", "mjd", "sunrise_h", "sunset_h", "noon_h", "length_h"), PROGRAM)
        yield "daylight", daylight(name, t)
        yield "day_length", day_length(name, t)
    elif suffix == "_paths":
        yield "sun_paths", sun_paths(name, Table(
            csv_path, ("kind", "line", "azimuth_deg", "elevation_deg", "latitude_deg"), PROGRAM))
    elif suffix == "_sun":
        yield "sun_position", sun_position(name, Table(
            csv_path, ("place", "mjd_local", "azimuth_deg", "seen_elevation_deg"), PROGRAM))
    elif suffix == "_azimuth":
        yield "target", target(name, Table(
            csv_path, ("mjd_local", "face", "test", "target_deg", "azimuth_deg", "sigma_arcsec"), PROGRAM))
    elif suffix == "_position":
        t = Table(csv_path, ("mjd_local", "face", "test", "sun_azimuth_deg", "correction_arcsec",
                             "sigma_north_m", "sigma_east_m", "correlation"), PROGRAM)
        yield "position", position(name, t)
        yield "sights", sights(name, t)
    else:
        yield "ut1", ut1(name, Table(csv_path, ("mjd", "ut1_minus_utc_s", "time_mjd"), PROGRAM))


def hours(h: float) -> str:
    minutes = int(round(h * 60))
    return f"{minutes // 60} h {minutes % 60:02d} min"


def light(t: Table) -> np.ndarray:
    """0 = night ... 4 = day for every part of the day (rows) and every date (columns)."""
    clock = (np.arange(24 * ROWS_PER_HOUR) + 0.5)[:, None] / ROWS_PER_HOUR
    noon, noon_h = t["noon_elevation_deg"], t["noon_h"]
    summer = np.round(np.diff(noon_h))     # +1 and -1 h where the clock changes
    out = np.zeros((len(clock), len(noon)), dtype=int)
    for level, (begin, end, limit) in enumerate(BEGINS, start=1):
        a, b = t[begin], t[end]
        # No dawn or dusk: lighter than the limit half a day around noon, or never.
        if level == 4:
            length = t["length_h"]
            always = length > 0
        else:
            always = noon > limit
        a = np.where(np.isfinite(a), a, np.where(always, noon_h - HALF_DAY, np.nan))
        b = np.where(np.isfinite(b), b, np.where(always, noon_h + HALF_DAY, np.nan))
        inside = (clock >= a) & (clock < b)
        # A dusk after midnight belongs to the early hours of the next date, and the other way round.
        inside[:, 1:] |= clock < b[:-1] - 24 + summer
        inside[:, :-1] |= clock >= a[1:] + 24 - summer
        out[inside] = level
    return out


def daylight(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd"])
    day = np.timedelta64(1, "D")
    edges = np.append(date, date[-1] + day)
    k_min, k_max = int(np.argmin(t["length_h"])), int(np.argmax(t["length_h"]))
    dates = t.text("date")
    zone = t.text("time_zone")[0]
    fig = style.figure(f"Day and night: {name}",
                       f"Shortest day {dates[k_min]}, {hours(t['length_h'][k_min])}; longest day "
                       f"{dates[k_max]}, {hours(t['length_h'][k_max])}", 6.0)
    ax = fig.subplots()
    rows = np.arange(24 * ROWS_PER_HOUR + 1) / ROWS_PER_HOUR
    ax.pcolormesh(edges, rows, light(t), cmap=ListedColormap(LIGHT), vmin=-0.5, vmax=4.5, rasterized=True)
    middle = date + day // 2
    mark = "o" if len(date) < 3 else None
    for column, color, width in (("sunrise_h", style.ORANGE, 2), ("sunset_h", style.ORANGE, 2),
                                 ("noon_h", style.INK, 1.2)):
        ax.plot(middle, t[column], color=color, lw=width, marker=mark)
    ax.set_ylim(0, 24)
    ax.set_yticks(range(0, 25, 3), [f"{h}:00" for h in range(0, 25, 3)])
    ax.set_xlim(edges[0], edges[-1])
    ax.set_ylabel(f"Local time ({zone})")
    style.date_axis(ax)
    ax.grid(visible=False)
    fig.legend(handles=[Patch(facecolor=c, edgecolor="#b5b5b5", lw=0.5, label=n)
                        for c, n in zip(LIGHT, LIGHT_NAMES)]
               + [Line2D([], [], color=style.ORANGE, lw=2, label="Sunrise, sunset"),
                  Line2D([], [], color=style.INK, lw=1.2, label="Noon")],
               loc="outside lower center", ncols=7, columnspacing=1.2, handlelength=1.5)
    return fig


def day_length(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd"])
    fig = style.figure(f"Length of the days: {name}",
                       "Equation of time = how much a sundial is ahead of the mean solar time", 7.2)
    axes = fig.subplots(3, 1, sharex=True)
    mark = "o" if len(date) < 3 else None
    for ax, column, label in zip(axes, ("length_h", "noon_elevation_deg", "equation_of_time_min"),
                                 ("Length of day [h]", "Sun at noon [deg]", "Equation of time [min]")):
        ax.plot(date, t[column], color=style.BLUE, lw=2, marker=mark)
        ax.set_ylabel(label)
        ax.margins(x=0.01)
    axes[2].axhline(0, color=style.INK_SOFT, lw=0.8)
    if "season_local" in t:
        for when, season in zip(t.text("season_local"), t.text("season")):
            if not when:
                continue
            x = np.datetime64(when.replace(" ", "T"))
            for ax in axes:
                ax.axvline(x, color=style.INK_SOFT, lw=0.8, ls=(0, (4, 3)))
            axes[0].annotate(season.partition(" (")[0], (x, 1), xycoords=("data", "axes fraction"),
                             xytext=(0, 2), textcoords="offset points", ha="center", fontsize=9,
                             color=style.INK_SOFT)
    style.date_axis(axes[2])
    return fig


def _pieces(azimuth: np.ndarray, elevation: np.ndarray, start: float) -> Tuple[np.ndarray, np.ndarray]:
    """Line with the azimuth from start to start + 360, interrupted where it jumps to the other side."""
    x = (azimuth - start) % 360 + start
    cut = np.flatnonzero(np.abs(np.diff(x)) > 180) + 1
    return np.insert(x, cut, np.nan), np.insert(np.asarray(elevation, dtype=float), cut, np.nan)


def sun_paths(name: str, t: Table) -> Figure:
    kind, line = np.array(t.text("kind")), np.array(t.text("line"))
    azimuth, elevation = t["azimuth_deg"], t["elevation_deg"]
    latitude = t.scalar("latitude_deg")
    start = 0.0 if latitude >= 0 else -180.0       # the noon Sun is in the middle
    fig = style.figure(f"Paths of the Sun: {name}",
                       "Each line of an hour shows the Sun at the same standard time through the year", 6.4)
    ax = fig.subplots()
    top = float(np.nanmax(elevation))
    for h in dict.fromkeys(line[kind == "hour"]):
        mine = (kind == "hour") & (line == h)
        up = np.where(elevation[mine] > 0, elevation[mine], np.nan)
        if np.isnan(up).all():
            continue
        x, y = _pieces(azimuth[mine], up, start)
        ax.plot(x, y, color="#a8a8a8", lw=1)
        k = int(np.nanargmax(y))
        ax.annotate(h, (x[k], y[k]), xytext=(0, 3), textcoords="offset points", ha="center",
                    fontsize=8, color=style.INK_SOFT)
    days = list(dict.fromkeys(line[kind == "day"]))
    order = ["21 Dec", "21 Jan", "21 Feb", "21 Mar", "21 Apr", "21 May", "21 Jun"]
    days.sort(key=lambda d: order.index(d) if d in order else len(order))
    other = {"21 Jan": "21 Nov", "21 Feb": "21 Oct", "21 Mar": "21 Sep", "21 Apr": "21 Aug", "21 May": "21 Jul"}
    for k, d in enumerate(days):
        mine = (kind == "day") & (line == d)
        x, y = _pieces(azimuth[mine], np.where(elevation[mine] > 0, elevation[mine], np.nan), start)
        color = style.SEQUENTIAL(0.95 - 0.7 * k / max(1, len(days) - 1))
        label = f"{d}, about {other[d]}" if d in other else d
        ax.plot(x, y, color=color, lw=2, label=label)
    ax.set_xlim(start, start + 360)
    ticks = np.arange(start, start + 361, 45)
    ax.set_xticks(ticks, [f"{COMPASS[int(a % 360) // 45]}\n{int(a % 360)}\N{DEGREE SIGN}" for a in ticks])
    ax.set_ylim(0, min(90.0, max(top, 1.0) * 1.08))
    ax.set_xlabel("Azimuth")
    ax.set_ylabel("Elevation of the Sun [deg]")
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def sun_position(name: str, t: Table) -> Figure:
    place = np.array(t.text("place"))
    places: List[str] = list(dict.fromkeys(place))
    shown = places[:len(style.CATEGORICAL)]
    seen = t["seen_elevation_deg"]
    tracks = [p for p in shown if np.sum(place == p) >= 3 and len(set(t["mjd_local"][place == p])) >= 3]
    in_time = [p for p in tracks if np.ptp(t["mjd_local"][place == p]) <= 3]
    note = "" if len(shown) == len(places) else f", {len(shown)} of {len(places)} places"
    fig = style.figure(f"The Sun on the sky: {name}",
                       f"Centre = zenith, edge = horizon{note}", 5.6 if in_time else 7.0)
    if in_time:
        grid = fig.add_gridspec(2, 2, width_ratios=(1.0, 1.15))
        dome = fig.add_subplot(grid[:, 0], projection="polar")
        upper = fig.add_subplot(grid[0, 1])
        lower = fig.add_subplot(grid[1, 1], sharex=upper)
    else:
        dome = fig.add_subplot(projection="polar")
    dome.set_theta_zero_location("N")
    dome.set_theta_direction(-1)
    dome.set_ylim(0, 90)
    dome.set_yticks([30, 60], ["60\N{DEGREE SIGN}", "30\N{DEGREE SIGN}"])
    dome.set_rlabel_position(20)
    dome.set_xticks(np.radians(np.arange(0, 360, 45)), COMPASS)
    for k in _labelled(t, seen):
        dome.annotate(t.text("local")[k][5:16], (np.radians(t["azimuth_deg"][k]), 90 - seen[k]),
                      xytext=(7, 4), textcoords="offset points", fontsize=8, color=style.INK_SOFT)
    for p, color in zip(shown, style.CATEGORICAL):
        mine = place == p
        line = p in in_time
        dome.plot(np.radians(t["azimuth_deg"][mine]), 90 - seen[mine], color=color, lw=2,
                  ls="-" if line else "none", marker=None if line else "o", ms=7, mec="white", label=p)
        if line:
            date = style.mjd_to_date(t["mjd_local"][mine])
            upper.plot(date, t["elevation_deg"][mine], color=color, lw=2)
            azimuth = t["azimuth_deg"][mine].astype(float)
            cut = np.flatnonzero(np.abs(np.diff(azimuth)) > 180) + 1
            lower.plot(np.insert(date, cut, np.datetime64("NaT", "ms")), np.insert(azimuth, cut, np.nan),
                       color=color, lw=2)
    if in_time:
        upper.axhline(0, color=style.INK_SOFT, lw=0.8)
        upper.set_ylabel("Elevation [deg]")
        upper.tick_params(labelbottom=False)
        lower.set_ylabel("Azimuth [deg]")
        lower.yaxis.set_major_locator(_right_angles())
        lower.set_xlabel("Local time")
        style.date_axis(lower)
    if len(shown) > 1:
        fig.legend(*dome.get_legend_handles_labels(), loc="outside lower center", ncols=4)
    return fig


def _labelled(t: Table, seen: np.ndarray) -> np.ndarray:
    """Points that get their time on the sky: all, or none if the labels would cover each other."""
    up = np.flatnonzero(np.isfinite(seen))
    azimuth, zenith = np.radians(t["azimuth_deg"][up]), 90 - seen[up]
    x, y = zenith * np.sin(azimuth), zenith * np.cos(azimuth)
    wide, high = (np.abs(v[:, None] - v[None, :]) for v in (x, y))
    close = (wide < LABEL_WIDTH) & (high < LABEL_HEIGHT)
    return up if len(up) <= MAX_LABELS and close.sum() == len(up) else up[:0]


def _right_angles():
    from matplotlib.ticker import MaxNLocator
    return MaxNLocator(nbins=6, steps=[1, 3, 4.5, 9, 10])


def ut1(name: str, t: Table) -> Figure:
    own, value, known = t["time_mjd"], t["time_ut1_minus_utc_s"], t["time_known"] > 0
    end = str(style.mjd_to_date(t["mjd"])[-1])[:10]
    fig = style.figure(f"Rotation of the Earth and the atomic clocks: {name}",
                       f"Each jump is a leap second; measured to {end}, later times keep the last value", 4.6)
    ax = fig.subplots()
    mjd, y = t["mjd"], t["ut1_minus_utc_s"]
    cut = np.flatnonzero(np.diff(y) > 0.5) + 1
    ax.plot(style.mjd_to_date(np.insert(mjd, cut, mjd[cut])), np.insert(y, cut, np.nan),
            color=style.BLUE, lw=1.6, label="UT1 \N{MINUS SIGN} UTC")
    for mask, label, face in ((known, "Your times", style.ORANGE), (~known, "Your times, estimate", "white")):
        if mask.any():
            ax.plot(style.mjd_to_date(own[mask]), value[mask], ls="none", marker="o", ms=8,
                    mfc=face, mec=style.ORANGE, mew=1.6, label=label)
    ax.axhline(0, color=style.INK_SOFT, lw=0.8)
    ax.set_ylabel("UT1 \N{MINUS SIGN} UTC [s]")
    style.date_axis(ax)
    ax.margins(x=0.01)
    style.legend_above(ax, 3)
    return fig


def _draw_sights(ax, t: Table, value: np.ndarray) -> None:
    """Values of the sights with their accuracy, by face; those left out are hollow."""
    date, face = style.mjd_to_date(t["mjd_local"]), t["face"]
    used = np.array(t.text("test")) != "left out"
    for f, color in ((1, style.BLUE), (2, style.ORANGE)):
        for keep in (True, False):
            mine = (face == f) & (used == keep)
            if mine.any():
                ax.errorbar(date[mine], value[mine], yerr=t["sigma_arcsec"][mine], fmt="o", ms=7, color=color,
                            mfc=color if keep else "white", mec=color, mew=1.5, lw=1,
                            label=f"Face {f}" + ("" if keep else ", left out"))
    style.date_axis(ax)
    ax.set_xlabel("Local time")


def _left_out(t: Table) -> str:
    n = t.text("test").count("left out")
    return f"; left out as gross errors: {n}" if n else ""


def target(name: str, t: Table) -> Figure:
    azimuth, sigma = t.scalar("azimuth_deg"), t.scalar("azimuth_sigma_arcsec")
    fig = style.figure(f"Azimuth of the target from the Sun: {name}",
                       f"Result {azimuth:.5f}\N{DEGREE SIGN}, standard deviation {sigma:.1f}\N{DOUBLE PRIME}"
                       + ("; the error of the axes moves the faces apart" if "axes_arcsec" in t else "")
                       + _left_out(t), 5.0)
    ax = fig.subplots()
    ax.axhspan(-sigma, sigma, color=style.BAND, lw=0, label="Standard deviation of the result")
    ax.axhline(0, color=style.INK_SOFT, lw=1)
    difference = (t["target_deg"] - azimuth + 180) % 360 - 180
    _draw_sights(ax, t, difference * 3600)
    ax.set_ylabel("Sight \N{MINUS SIGN} result [arcsec]")
    fig.legend(loc="outside lower center", ncols=5)
    return fig


def sights(name: str, t: Table) -> Figure:
    fig = style.figure(f"Measured elevations of the Sun: {name}",
                       "Difference from the elevation computed for the resulting place" + _left_out(t), 5.0)
    ax = fig.subplots()
    ax.axhline(0, color=style.INK_SOFT, lw=1)
    _draw_sights(ax, t, -t["correction_arcsec"])
    ax.set_ylabel("Measured \N{MINUS SIGN} computed [arcsec]")
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def position(name: str, t: Table) -> Figure:
    """Each elevation gives a line across the direction to the Sun; 1 arcsec = 31 m."""
    sn, se, r = t.scalar("sigma_north_m"), t.scalar("sigma_east_m"), t.scalar("correlation")
    lat, lon = t.scalar("latitude_deg"), t.scalar("longitude_deg")
    fig = style.figure(f"Place from the Sun: {name}",
                       f"Latitude {lat:.5f}\N{DEGREE SIGN}, longitude {lon:.5f}\N{DEGREE SIGN}; "
                       "a line = all places with the measured elevation" + _left_out(t), 7.6)
    ax = fig.subplots()
    used = np.array(t.text("test")) != "left out"
    shift = -t["correction_arcsec"] * METRES_PER_ARCSEC
    azimuth = np.radians(t["sun_azimuth_deg"])
    values, vectors = np.linalg.eigh(np.array([[se * se, r * se * sn], [r * se * sn, sn * sn]]))
    half = np.sqrt(np.maximum(values, 0) * CHI2_95)
    site = np.array([t.scalar("site_east_m"), t.scalar("site_north_m")])
    near = np.hypot(*site) < 5 * half[1]
    size = 1.25 * max(half[1], np.abs(site).max() if near else 0, np.abs(shift[used]).max())
    for keep, color, label in ((True, style.RAW, "Sights"), (False, style.ORANGE, "Sights left out")):
        for k in np.flatnonzero(used == keep):
            foot = shift[k] * np.array([np.sin(azimuth[k]), np.cos(azimuth[k])])
            along = 3 * size * np.array([np.cos(azimuth[k]), -np.sin(azimuth[k])])
            ax.plot(*np.column_stack((foot - along, foot + along)), color=color, lw=1.1, label=label,
                    ls="-" if keep else "--")
            label = None
    ax.add_patch(Ellipse((0, 0), 2 * half[1], 2 * half[0], fc="none", ec=style.BLUE_DARK, lw=2,
                         angle=np.degrees(np.arctan2(vectors[1, 1], vectors[0, 1])), zorder=3,
                         label="Error ellipse, 95 %"))
    ax.plot(0, 0, "o", color=style.BLUE_DARK, ms=9, mec="white", zorder=4, label="Result")
    if near:
        ax.plot(*site, "D", color=style.ORANGE, ms=8, mec="white", zorder=4,
                label=f"Given place, {t.text('site')[0].replace('_', ' ')}")
    ax.set_xlim(-size, size)
    ax.set_ylim(-size, size)
    ax.set_aspect("equal")
    ax.set_xlabel("East of the result [m]")
    ax.set_ylabel("North of the result [m]")
    fig.legend(loc="outside lower center", ncols=5)
    return fig
