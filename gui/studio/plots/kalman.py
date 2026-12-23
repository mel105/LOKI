"""
Plots of loki_kalman, drawn from kalman_[dataset]_[parameter]_filter.csv:

    overview     measurements and the estimated state, its uncertainty, Kalman gain
    forecast     end of the series and the forecast
    innovations  measurement minus prediction, with the expected range
    diagnostics  distribution and autocorrelation of the innovations
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name
from .table import Table

COLUMNS = ("mjd", "measured", "filtered", "filtered_std", "innovation", "innovation_std", "gain")
Z95 = 1.96
TAIL_PER_FORECAST = 5
MIN_TAIL = 100


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("kalman", csv_path)
    t = Table(csv_path, COLUMNS, "loki_kalman")
    yield "overview", overview(name, t)
    if "forecast" in t:
        yield "forecast", forecast(name, t)
    v, s = t["innovation"], t["innovation_std"]
    if np.nanstd(v) > series.SAME:
        yield "innovations", innovations(name, t["mjd"], v, s)
        yield "diagnostics", series.diagnostics(name, t["mjd"], v,
                                               "Innovations (measurement minus prediction)")


def _state(t: Table) -> Tuple[str, np.ndarray, np.ndarray]:
    kind = "smoothed" if "smoothed" in t else "filtered"
    return kind, t[kind], t[kind + "_std"]


def overview(name: str, t: Table) -> Figure:
    date = style.mjd_to_date(t["mjd"])
    kind, x, _ = _state(t)
    fig, axes = series.stack(
        f"Kalman filter: {name}",
        f"{series.span(date)}, {len(date):,} values, model {t.label('model')}, "
        f"Q = {t.scalar('q'):.3g}, R = {t.scalar('r'):.3g}", 3, 7.8, (2, 1, 1))
    a, b, c = axes
    series.raw_line(a, date, t["measured"], "measured")
    series.line(a, date, x, kind, lw=1.0)
    a.set_title(f"Measurements and {kind} series")
    a.set_ylabel("Value")
    style.legend_above(a, 2)
    b.plot(date, t["filtered_std"], color=style.BLUE, lw=1.8, label="filter")
    if kind == "smoothed":
        b.plot(date, t["smoothed_std"], color=style.ORANGE, lw=1.8, label="smoother")
        style.legend_above(b, 2)
    b.set_ylim(bottom=0)
    b.set_title("Standard deviation of the estimate")
    b.set_ylabel("Std. deviation")
    c.plot(date, t["gain"], color=style.BLUE, lw=1.8)
    c.set_ylim(0, 1.05 * max(1.0, float(np.nanmax(t["gain"]))))
    c.set_title("Kalman gain (0 = trusts the model, 1 = trusts the measurement)")
    c.set_ylabel("Gain")
    series.finish_time(axes, date)
    return fig


def forecast(name: str, t: Table) -> Figure:
    y, s = t["forecast"], t["forecast_std"]
    mjd = t["mjd"]
    ahead = style.mjd_to_date(t["forecast_mjd"])
    tail = slice(-min(len(mjd), max(MIN_TAIL, TAIL_PER_FORECAST * len(y))), None)
    date = style.mjd_to_date(mjd[tail])
    x, std = t["filtered"][tail], t["filtered_std"][tail]
    fig = style.figure(f"Kalman forecast: {name}",
                       f"{series.plural(len(y), 'step')}, "
                       f"{series.duration(t['forecast_mjd'][-1] - mjd[-1])} after "
                       f"{str(date[-1].astype('datetime64[s]')).replace('T', ' ')}", 4.4)
    ax = fig.subplots()
    ax.fill_between(date, x - Z95 * std, x + Z95 * std, color=style.BAND, lw=0)
    ax.plot(date, t["measured"][tail], ls="none", marker="o", ms=3, color=style.RAW, mew=0,
            label="measured")
    ax.plot(date, x, color=style.BLUE_DARK, lw=1.8, label="filtered")
    ax.fill_between(ahead, y - Z95 * s, y + Z95 * s, color=style.ORANGE, alpha=0.2, lw=0,
                    label="95 % interval")
    ax.plot(ahead, y, color=style.ORANGE, lw=2, label="forecast")
    ax.set_xlim(date[0], ahead[-1])
    ax.set_ylabel("Value")
    style.legend_above(ax, 4)
    style.date_axis(ax)
    return fig


def innovations(name: str, mjd: np.ndarray, v: np.ndarray, s: np.ndarray) -> Figure:
    date = style.mjd_to_date(mjd)
    ok = np.isfinite(v) & np.isfinite(s)
    inside = 100 * np.mean(np.abs(v[ok]) <= Z95 * s[ok])
    fig = style.figure(f"Kalman innovations: {name}",
                       f"{inside:.1f} % of the values lie in the expected 95 % range", 3.8)
    ax = fig.subplots()
    series.line(ax, date, v, "innovation", style.BLUE, 0.6)
    # The first steps start from an unknown state, their range would hide the rest.
    top = 1.3 * max(np.nanmax(np.abs(v)), Z95 * float(np.nanmedian(s)))
    for sign in (1, -1):
        ax.plot(date, sign * Z95 * s, color=style.ORANGE, lw=1.6,
                label="expected range (95 %)" if sign == 1 else None)
    ax.set_ylim(-top, top)
    ax.set_xlim(date[0], date[-1])
    ax.set_ylabel("Measured minus predicted")
    style.legend_above(ax, 2)
    style.date_axis(ax)
    return fig
