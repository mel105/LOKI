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
