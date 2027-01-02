"""
Plots of loki_gnss_qc (gnss_qc_[station]_[table].csv).

epochs:
    satellites              recorded satellites, clock of the receiver, gaps of the file
tracking:
    tracking_[system]       when each satellite was visible and recorded, interruptions of the phase
signals:
    signals                 completeness, multipath and strength of every signal
    signals_elevation       multipath and strength by elevation
directions:
    sky                     multipath and strength of signals by direction
orbits:
    orbits                  distance of SP3 positions from the computed orbit, every satellite
    orbits_[system]         the same in time
elements:
    constellation           planes of orbits and satellites in them
    elements_[system]       change of the size, shape and tilt of orbits
clocks:
    clocks                  noise of every clock
    clocks_[system]         error of clocks without a line, jumps
navigation:
    navigation              broadcast messages against SP3, every satellite
    navigation_[system]     the same in time
"""

from __future__ import annotations

from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure
from matplotlib.lines import Line2D
from matplotlib.patches import Patch

from . import series, style
from .gnss import SYSTEMS, _broken, _sky_grid
from .names import series_name, table_kind
from .table import Table

PROGRAM = "loki_gnss_qc"
MISSED = "#c9cbd3"              # visible, but not recorded
NO_DATA = "#fbe7b0"             # nothing recorded at all
STEADY_MS = 0.01                # a clock that changes less is drawn in nanoseconds
CELL_ELEVATION, CELL_AZIMUTH = 5.0, 10.0        # of the sky [deg]
ROW_IN = 0.19                   # height of one satellite
# Colour, mark and description of each kind of interruption.
KINDS = {
    "gap": (style.CATEGORICAL[7], "|", "Satellite lost"),
    "reported": (style.INK, "v", "Loss of lock reported by the receiver"),
    "slip": (style.CATEGORICAL[3], "D", "Slip found between two frequencies"),
}


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("gnss_qc", csv_path)
    kind = table_kind("gnss_qc", csv_path)
    if kind == "_epochs":
        yield "satellites", satellites(name, Table(csv_path, ("mjd_gps", "clock_ms", "jump_mjd_gps"), PROGRAM))
    elif kind == "_tracking":
        t = Table(csv_path, ("satellite", "start_mjd_gps", "visible_satellite", "interruption_satellite",
                             "gap_start_mjd_gps", "mask_deg"), PROGRAM)
        present = {s[:1] for s in t.text("satellite")}
        for letter in (s for s in SYSTEMS if s in present):
            yield f"tracking_{SYSTEMS[letter][0].lower()}", tracking(name, letter, t)
    elif kind == "_signals":
        t = Table(csv_path, ("signal", "codes_percent", "multipath_m", "ring_signal"), PROGRAM)
        yield "signals", signals(name, t)
        yield "signals_elevation", signals_elevation(name, t)
    elif kind == "_orbits":
        t = Table(csv_path, ("satellite", "rms_up_m", "point_satellite", "up_m", "wrong_satellite"), PROGRAM)
        yield "orbits", orbits(name, t)
        for letter in _systems(t.text("point_satellite")):
            yield f"orbits_{SYSTEMS[letter][0].lower()}", orbits_in_time(name, letter, t)
    elif kind == "_elements":
        t = Table(csv_path, ("satellite", "mjd_gps", "semi_major_axis_km", "node_deg",
                             "argument_of_latitude_deg"), PROGRAM)
        yield "constellation", constellation(name, t)
        for letter in _systems(t.text("satellite")):
            yield f"elements_{SYSTEMS[letter][0].lower()}", elements_in_time(name, letter, t)
    elif kind == "_clocks":
        t = Table(csv_path, ("satellite", "noise_ns", "point_satellite", "point_ns", "jump_satellite"), PROGRAM)
        yield "clocks", clocks(name, t)
        for letter in _systems(t.text("point_satellite")):
            yield f"clocks_{SYSTEMS[letter][0].lower()}", clocks_in_time(name, letter, t)
    elif kind == "_navigation":
        t = Table(csv_path, ("satellite", "rms_distance_m", "point_satellite", "distance_m", "antennas"), PROGRAM)
        yield "navigation", navigation(name, t)
        for letter in _systems(t.text("point_satellite")):
            yield f"navigation_{SYSTEMS[letter][0].lower()}", navigation_in_time(name, letter, t)
    else:
        yield "sky", sky(name, Table(csv_path, ("signal", "elevation_deg", "azimuth_deg", "multipath_m",
                                                "strength_dbhz"), PROGRAM))


def satellites(name: str, t: Table) -> Figure:
    keys = [(w.lower(), w, c) for w, c in SYSTEMS.values() if w.lower() in t and t[w.lower()].any()]
    clock = t["clock_ms"]
    has_clock = np.isfinite(clock).any()
    total = np.sum([t[k] for k, _, _ in keys], axis=0)
    date, columns = _broken(t["mjd_gps"], *[t[k] for k, _, _ in keys], clock)
    jumps = t["jump_mjd_gps"]
    summary = (f"{series.span(date)} GPS time, {total.min():.0f} to {total.max():.0f} satellites together, "
               f"mean {total.mean():.1f}")
    fig, axes = series.stack(f"Recorded satellites: {name}", summary, len(keys) + has_clock,
                             1.4 + 1.5 * (len(keys) + has_clock))
    top = max(float(t[k].max()) for k, _, _ in keys) + 1
    for ax, (_, what, color), y in zip(axes, keys, columns):
        ax.plot(date, y, color=color, lw=1.2, drawstyle="steps-post")
        ax.set_ylim(0, top)
        ax.set_title(what)
        ax.set_ylabel("Satellites")
    if has_clock:
        ax = axes[-1]
        middle = float(np.nanmedian(clock))
        steady = np.nanmax(clock) - np.nanmin(clock) < STEADY_MS
        ax.plot(date, (columns[-1] - middle) * 1e6 if steady else columns[-1], color=style.INK, lw=1.2)
        for x in style.mjd_to_date(jumps):
            ax.axvline(x, color=style.ORANGE, lw=0.8)
        ax.set_title("Clock of the receiver" + (f", {series.plural(len(jumps), 'jump')}" if len(jumps) else "")
                     + (f", {style.minus(f'{middle * 1000:+.1f}')} \N{MICRO SIGN}s and the changes below" if steady else ""))
        ax.set_ylabel("Error [ns]" if steady else "Error [ms]")
    series.finish_time(axes, date)
    return fig


def tracking(name: str, letter: str, t: Table) -> Figure:
    what, color = SYSTEMS[letter]
    visible, seen = t.text("visible_satellite"), t.text("satellite")
    lost = np.array(t.text("interruption_satellite"))
    kinds = np.array(t.text("interruption_kind"))
    rows: Dict[str, int] = {s: i for i, s in enumerate(
        sorted({s for s in (*visible, *seen) if s[:1] == letter}))}
    at = np.array([s[:1] == letter for s in lost], dtype=bool)
    mask = t.scalar("mask_deg")
    # Without the NAV file nothing is known about elevations and everything is drawn.
    high = at & (t["interruption_elevation_deg"] >= mask) if visible else at
    summary = f"{series.plural(int(high.sum()), 'interruption')} of the phase"
    if visible:
        summary += (f" over the elevation mask {mask:g}\N{DEGREE SIGN}; {at.sum() - high.sum()} under it "
                    "or of satellites without an ephemeris are not drawn")
    fig = style.figure(f"Tracking of {what}: {name}", summary,
                       1.5 + ROW_IN * len(rows))
    ax = fig.subplots()

    def bars(names: List[str], start: np.ndarray, end: np.ndarray, thick: float, fill: str) -> None:
        use = [i for i, s in enumerate(names) if s[:1] == letter]
        a, b = style.mjd_to_date(start[use]), style.mjd_to_date(end[use])
        ax.barh([rows[names[i]] for i in use], b - a, left=a, height=thick, color=fill, lw=0)

    if visible:
        bars(visible, t["visible_start_mjd_gps"], t["visible_end_mjd_gps"], 0.9, MISSED)
    bars(seen, t["start_mjd_gps"], t["end_mjd_gps"], 0.5, color)
    handles = [Patch(color=color, label="Recorded")]
    if visible:
        handles.append(Patch(color=MISSED, label="Should be visible over the mask"))
    for kind, (ink, mark, text) in KINDS.items():
        use = np.flatnonzero(high & (kinds == kind)) if len(lost) else []
        if len(use) == 0:
            continue
        ax.plot(style.mjd_to_date(t["interruption_mjd_gps"][use]), [rows[lost[i]] for i in use], ls="",
                marker=mark, ms=8 if mark == "|" else 4, color=ink)
        handles.append(Line2D([], [], ls="", marker=mark, ms=8 if mark == "|" else 5, color=ink, label=text))
    for a, b in zip(style.mjd_to_date(t["gap_start_mjd_gps"]), style.mjd_to_date(t["gap_end_mjd_gps"])):
        ax.axvspan(a, b, color=NO_DATA, lw=0, zorder=0)
    if len(t["gap_start_mjd_gps"]):
        handles.append(Patch(color=NO_DATA, label="Nothing recorded"))
    ax.set_yticks(range(len(rows)), list(rows), fontsize=8)
    ax.set_ylim(len(rows) - 0.4, -0.6)
    style.date_axis(ax)
    ax.grid(axis="y", visible=False)
    ax.set_xlabel("GPS time")
    fig.legend(handles=handles, loc="outside lower center", ncols=len(handles), columnspacing=1.4)
    return fig


def signals(name: str, t: Table) -> Figure:
    names = t.text("signal")
    y = np.arange(len(names))
    colors = [SYSTEMS[s[:1]][1] for s in names]
    complete = t["codes_percent"]
    panels = [("multipath_m", "Multipath and noise of the code", "RMS [m]", "{:.2f}", 0.0),
              ("strength_dbhz", "Strength", "Mean [dB-Hz]", "{:.0f}", 0.0)]
    if np.isfinite(complete).any():
        panels.insert(0, ("codes_percent", "Recorded codes", "Of the expected ones [%]", "{:.0f}", 0.0))
    fig = style.figure(f"Quality of signals: {name}", "First letter = constellation, then band and kind of tracking. "
                       "Data over the elevation mask", 1.3 + 0.25 * len(names))
    for ax, (column, title, unit, fmt, left) in zip(fig.subplots(1, len(panels), sharey=True, squeeze=False)[0], panels):
        v = t[column]
        ax.barh(y, np.nan_to_num(v), color=colors, height=0.7)
        for i in np.flatnonzero(np.isfinite(v)):
            ax.text(v[i], i, " " + fmt.format(v[i]), va="center", fontsize=8.5)
        ax.set_xlim(left, 1.15 * np.nanmax(v) if np.isfinite(v).any() else 1)
        ax.set_title(title)
        ax.set_xlabel(unit)
        ax.grid(axis="y", visible=False)
        ax.set_yticks(y, names)
        ax.set_ylim(len(names) - 0.4, -0.6)
    return fig


def signals_elevation(name: str, t: Table) -> Figure:
    names = np.array(t.text("ring_signal"))
    present = [c for c in SYSTEMS if any(s[:1] == c for s in names)]
    fig = style.figure(f"Signals by elevation: {name}",
                       "Low satellites have weaker signals and more multipath",
                       1.0 + 2.5 * max(1, len(present)))
    axes = fig.subplots(max(1, len(present)), 2, sharex=True, sharey="col", squeeze=False)
    for (left, right), c in zip(axes, present):
        own = sorted({s for s in names if s[:1] == c})
        for k, s in enumerate(own):
            use = names == s
            ink = style.CATEGORICAL[k % len(style.CATEGORICAL)]
            line = "-" if k < len(style.CATEGORICAL) else "--"
            for ax, column in ((left, "ring_multipath_m"), (right, "ring_strength_dbhz")):
                ax.plot(t["ring_elevation_deg"][use], t[column][use], color=ink, ls=line, lw=1.6, label=s)
        left.set_title(f"{SYSTEMS[c][0]}, multipath and noise")
        right.set_title(f"{SYSTEMS[c][0]}, strength")
        left.set_ylabel("RMS [m]")
        right.set_ylabel("[dB-Hz]")
        right.legend(loc="center left", bbox_to_anchor=(1.0, 0.5))
    axes[0][0].set_ylim(bottom=0)
    for ax in axes[-1]:
        ax.set_xlim(0, 90)
        ax.set_xticks(range(0, 91, 15))
        ax.set_xlabel("Elevation [\N{DEGREE SIGN}]")
    return fig


def _cells(t: Table, letter: str) -> Tuple[np.ndarray, np.ndarray]:
    """Multipath of all signals together and strength against the mean of the same elevation."""
    names = np.array(t.text("signal"))
    shape = (int(90 / CELL_ELEVATION), int(360 / CELL_AZIMUTH))
    row = (t["elevation_deg"] // CELL_ELEVATION).astype(int)
    col = (t["azimuth_deg"] // CELL_AZIMUTH).astype(int)
    squares, strengths = [], []
    for s in sorted({s for s in names if s[:1] == letter}):
        use = names == s
        mp, snr = np.full(shape, np.nan), np.full(shape, np.nan)
        mp[row[use], col[use]] = t["multipath_m"][use] ** 2
        snr[row[use], col[use]] = t["strength_dbhz"][use]
        squares.append(mp)
        strengths.append(snr - _mean(snr, 1)[:, None])
    return np.sqrt(_mean(np.array(squares), 0)), _mean(np.array(strengths), 0)


def _mean(values: np.ndarray, axis: int) -> np.ndarray:
    """Mean without missing values, missing where there is none (and no warning)."""
    ok = np.isfinite(values)
    n = ok.sum(axis=axis)
    return np.where(n > 0, np.where(ok, values, 0).sum(axis=axis) / np.maximum(n, 1), np.nan)


def sky(name: str, t: Table) -> Figure:
    present = [c for c in SYSTEMS if any(s[:1] == c for s in t.text("signal"))]
    cells = {c: _cells(t, c) for c in present}
    fig = style.figure(f"Quality of signals on the sky: {name}",
                       "All signals of a constellation together. Centre = straight above the antenna, edge = horizon",
                       1.0 + 7.4 * (1 if len(present) < 2 else 0.78))
    axes = fig.subplots(2, max(1, len(present)), squeeze=False)
    worst = np.concatenate([m[np.isfinite(m)] for m, _ in cells.values()] or [np.ones(1)])
    weak = np.concatenate([np.abs(s[np.isfinite(s)]) for _, s in cells.values()] or [np.ones(1)])
    top = float(np.percentile(worst, 98)) if len(worst) else 1.0
    span = max(1.0, float(np.percentile(weak, 98))) if len(weak) else 1.0
    azimuth = np.radians(np.arange(0, 361, CELL_AZIMUTH))
    zenith = 90 - np.arange(0, 91, CELL_ELEVATION)
    x, y = zenith[:, None] * np.sin(azimuth), zenith[:, None] * np.cos(azimuth)
    images = [None, None]
    for k, c in enumerate(present):
        for i, (cmap, low, high) in enumerate(((style.SEQUENTIAL, 0, top), (style.DIVERGING.reversed(), -span, span))):
            ax = axes[i][k]
            images[i] = ax.pcolormesh(x, y, cells[c][i], cmap=cmap, vmin=low, vmax=high, rasterized=True)
            _sky_grid(ax)
            ax.set_title(SYSTEMS[c][0], loc="center")
    if present:
        style.colorbar(fig, images[0], list(axes[0]), "Multipath and noise, RMS [m]")
        style.colorbar(fig, images[1], list(axes[1]), "Strength against the mean\nof the same elevation [dB-Hz]")
    return fig


# =============================================================================
#  Products: SP3, CLK and NAV
# =============================================================================

AXES = (("up_m", "Height", style.BLUE), ("along_m", "Along the flight", style.ORANGE),
        ("across_m", "Across the flight", style.CATEGORICAL[2]))
PAUSE_DAYS = 0.045              # a longer gap breaks a line
NAMED = 3                       # so many of the worst satellites have their own colour
NAMED_COLORS = (style.INK, style.CATEGORICAL[6], style.CATEGORICAL[7])


def _systems(satellites: List[str]) -> List[str]:
    present = {s[:1] for s in satellites}
    return [c for c in SYSTEMS if c in present]


def _by_satellite(t: Table, columns, title: str, summary: str, unit: str, log: bool = False, marks=()) -> Figure:
    """Dots for every satellite, one panel for every constellation. marks = (satellites, text)."""
    names = t.text("satellite")
    letters = _systems(names)
    fig = style.figure(title, summary, 1.3 + 1.75 * max(1, len(letters)))
    axes = fig.subplots(max(1, len(letters)), 1, squeeze=False, sharey=True)[:, 0]
    for ax, c in zip(axes, letters):
        rows = [i for i, s in enumerate(names) if s[:1] == c]
        x = np.arange(len(rows))
        for column, _, color in columns:
            ax.plot(x, t[column][rows], ls="", marker="o", ms=5, color=color)
        for k, i in enumerate(rows):
            if not any(np.isfinite(t[column][i]) for column, _, _ in columns):
                ax.text(k, 0.5, "no data", transform=ax.get_xaxis_transform(), rotation=90, ha="center", va="center",
                        fontsize=8, color=style.INK_SOFT)
        if marks:
            for k in (k for k, i in enumerate(rows) if names[i] in marks[0]):
                ax.axvspan(k - 0.5, k + 0.5, color=NO_DATA, lw=0, zorder=0)
        ax.set_xticks(x, [names[i] for i in rows], rotation=90 if len(rows) > 24 else 0, fontsize=8)
        ax.set_xlim(-0.7, max(len(rows), 12) - 0.3)
        ax.set_title(SYSTEMS[c][0])
        ax.set_ylabel(unit)
        ax.grid(axis="x", visible=False)
        if log:
            ax.set_yscale("log")
    if not log:
        axes[0].set_ylim(0, None)
    handles = [Line2D([], [], ls="", marker="o", ms=5, color=color, label=label) for _, label, color in columns]
    if marks and marks[0]:
        handles.append(Patch(color=NO_DATA, label=marks[1]))
    if len(handles) > 1:
        fig.legend(handles=handles, loc="outside lower center", ncols=len(handles))
    return fig


def _in_time(t: Table, letter: str, panels, title: str, summary: str, satellite: str = "point_satellite",
             time: str = "point_mjd_gps", panel_height: float = 1.65):
    """Lines of all satellites of a constellation; panels = (values, title, unit). The worst ones are named."""
    names = np.array(t.text(satellite))
    rows = {s: np.flatnonzero(names == s) for s in sorted({s for s in names if s[:1] == letter})}
    first = panels[-1][0]
    size = {s: float(np.sqrt(np.nanmean(first[i] ** 2))) if np.isfinite(first[i]).any() else 0.0 for s, i in rows.items()}
    worst = sorted(size, key=size.get, reverse=True)[:NAMED] if len(rows) > 1 else list(rows)
    fig, axes = series.stack(title, summary, len(panels), 1.5 + panel_height * len(panels))
    for ax, (values, what, unit) in zip(axes, panels):
        for s, i in rows.items():
            named = s in worst
            pause = np.flatnonzero(np.diff(t[time][i]) > PAUSE_DAYS) + 1
            ax.plot(np.insert(style.mjd_to_date(t[time][i]), pause, np.datetime64("NaT", "us")),
                    np.insert(values[i], pause, np.nan), lw=1.4 if named else 0.8, alpha=1.0 if named else 0.45,
                    color=NAMED_COLORS[worst.index(s)] if named else SYSTEMS[letter][1], zorder=3 if named else 2)
        ax.set_title(what)
        ax.set_ylabel(unit)
    handles = [Line2D([], [], color=NAMED_COLORS[k], lw=1.6, label=s) for k, s in enumerate(worst)]
    if len(rows) > len(worst):
        handles.append(Line2D([], [], color=SYSTEMS[letter][1], lw=1, alpha=0.6, label=f"{len(rows) - len(worst)} others"))
    fig.legend(handles=handles, loc="outside lower center", ncols=len(handles))
    use = np.concatenate(list(rows.values()))
    series.finish_time(axes, style.mjd_to_date(np.sort(t[time][use])))
    return fig, axes


def _mark(ax, x, text: str) -> None:
    """Text at the upper end of a vertical line."""
    ax.annotate(text, (x, 1), xycoords=("data", "axes fraction"), xytext=(3, -2), textcoords="offset points",
                fontsize=8, va="top", color=style.CATEGORICAL[7])


def _space(t: Table, *columns: str) -> np.ndarray:
    return np.sqrt(sum(t[c] ** 2 for c in columns))


def orbits(name: str, t: Table) -> Figure:
    wrong = t.text("wrong_satellite")
    total = _space(t, "rms_up_m", "rms_along_m", "rms_across_m")
    ok = total[np.isfinite(total)]
    summary = "RMS of SP3 positions against an orbit computed for every satellite"
    if len(ok):
        summary += f", in space {ok.min():.2f} to {ok.max():.2f} m. {series.plural(len(wrong), 'single wrong position')}"
    return _by_satellite(t, [(f"rms_{c}", label, color) for c, label, color in AXES],
                         f"Precise orbits: {name}", summary, "RMS [m]",
                         marks=(set(wrong), "Has a single wrong position"))


def orbits_in_time(name: str, letter: str, t: Table) -> Figure:
    fig, axes = _in_time(t, letter, [(t[c], label, "[m]") for c, label, _ in AXES]
                         + [(_space(t, *(c for c, _, _ in AXES)), "In space", "[m]")],
                         f"Precise orbits of {SYSTEMS[letter][0]}: {name}",
                         "SP3 position minus the computed orbit"
                         + (". Lines = single wrong positions, left out of the orbit"
                            if any(s[:1] == letter for s in t.text("wrong_satellite")) else ""))
    for s, x in zip(t.text("wrong_satellite"), style.mjd_to_date(t["wrong_mjd_gps"])):
        if s[:1] == letter:
            for ax in axes:
                ax.axvline(x, color=style.CATEGORICAL[7], lw=0.9)
            _mark(axes[0], x, s)
    return fig


def constellation(name: str, t: Table) -> Figure:
    names, mjd = np.array(t.text("satellite")), t["mjd_gps"]
    start = mjd.min()
    at = np.flatnonzero(mjd < start + 1e-6)
    letters = _systems(list(names[at]))
    rows = (len(letters) + 1) // 2
    when = style.mjd_to_date(np.array([start]))[0].item()
    fig = style.figure(f"Constellations: {name}", f"Computed orbits at {when:%Y-%m-%d %H:%M} GPS time. "
                       "Satellites above each other fly in one plane", 1.0 + 3.6 * max(1, rows))
    axes = fig.subplots(max(1, rows), 2, squeeze=False, sharex=True, sharey=True).ravel()
    for ax, c in zip(axes, letters):
        use = at[[s[:1] == c for s in names[at]]]
        x, y = t["node_deg"][use], t["argument_of_latitude_deg"][use]
        ax.plot(x, y, ls="", marker="o", ms=6, color=SYSTEMS[c][1])
        for i, a, b in zip(use, x, y):
            ax.annotate(names[i], (a, b), xytext=(5, 0), textcoords="offset points", fontsize=7.5, va="center")
        size = t["semi_major_axis_km"][use]
        tilt = t["inclination_deg"][use]
        ax.set_title(f"{SYSTEMS[c][0]}: {size.min():,.0f} to {size.max():,.0f} km, "
                     f"tilt {tilt.min():.0f} to {tilt.max():.0f}\N{DEGREE SIGN}")
        ax.set_xlim(0, 375)
        ax.set_ylim(0, 360)
        ax.set_xticks(range(0, 361, 60))
        ax.set_yticks(range(0, 361, 60))
        ax.tick_params(labelbottom=True)
    for ax in axes[len(letters):]:
        ax.set_visible(False)
    for i, ax in enumerate(axes[:len(letters)]):
        ax.set_xlabel("Ascending node [\N{DEGREE SIGN}]")
        if i % 2 == 0:
            ax.set_ylabel("Angle from the node [\N{DEGREE SIGN}]")
    return fig


def elements_in_time(name: str, letter: str, t: Table) -> Figure:
    names = np.array(t.text("satellite"))

    def change(column: str, factor: float) -> np.ndarray:
        out = np.full(len(names), np.nan)
        for s in {s for s in names if s[:1] == letter}:
            i = np.flatnonzero(names == s)
            out[i] = (t[column][i] - t[column][i].mean()) * factor
        return out

    return _in_time(t, letter, [(change("eccentricity", 1e6), "Eccentricity", "[10\N{SUPERSCRIPT MINUS}\N{SUPERSCRIPT SIX}]"),
                                (change("inclination_deg", 3600), "Tilt to the equator", "[\N{DOUBLE PRIME}]"),
                                (change("semi_major_axis_km", 1), "Semi-major axis", "[km]")],
                    f"Elements of the orbits of {SYSTEMS[letter][0]}: {name}",
                    "Change against the mean. The flattening of the Earth, the Moon and the Sun change the ellipse",
                    "satellite", "mjd_gps")[0]


def clocks(name: str, t: Table) -> Figure:
    return _by_satellite(t, [("noise_ns", "Noise", style.BLUE)], f"Noise of satellite clocks: {name}",
                         "Change of the clock that the two previous epochs do not predict. 1 ns = 30 cm in the distance",
                         "[ns]", log=True, marks=(set(t.text("jump_satellite")), "Has a jump"))


def clocks_in_time(name: str, letter: str, t: Table) -> Figure:
    jumps = [(s, x, v) for s, x, v in zip(t.text("jump_satellite"), style.mjd_to_date(t["jump_mjd_gps"]), t["jump_ns"])
             if s[:1] == letter]
    fig, axes = _in_time(t, letter, [(t["point_ns"], "", "[ns]")], f"Clocks of {SYSTEMS[letter][0]}: {name}",
                         f"Error without the line of every clock, {series.plural(len(jumps), 'jump')} found",
                         panel_height=3.5)
    for s, x, v in jumps:
        axes[0].axvline(x, color=style.CATEGORICAL[7], lw=0.9)
        _mark(axes[0], x, style.minus(f"{s} {v:+.1f} ns"))
    return fig


def navigation(name: str, t: Table) -> Figure:
    note = "" if t.scalar("antennas") else ". Without ANTEX the height contains the offset of the antenna"
    columns = [(f"rms_{c}", label, color) for c, label, color in AXES]
    return _by_satellite(t, columns + [("rms_clock_m", "Clock", style.CATEGORICAL[3]),
                                       ("rms_distance_m", "Effect on a distance", style.INK)],
                         f"Broadcast messages: {name}", "RMS against the precise orbits and clocks" + note, "RMS [m]", log=True)


def navigation_in_time(name: str, letter: str, t: Table) -> Figure:
    return _in_time(t, letter, [(t[c], label, "[m]") for c, label, _ in AXES]
                    + [(t["clock_m"], "Clock", "[m]"), (t["distance_m"], "Effect on a distance", "[m]")],
                    f"Broadcast messages of {SYSTEMS[letter][0]}: {name}",
                    "Message minus the precise orbit and clock. Clocks without the part common to the constellation")[0]
