"""
Plots of loki_arima, drawn from [dataset]_[parameter]_arima.csv:

    overview     original series, modelled series with the fit, what the model left
    forecast     end of the modelled series and the forecast
    correlogram  ACF and PACF of the series and of what the model left
    diagnostics  distribution and autocorrelation of what the model left
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name

COLUMNS = ("mjd", "original", "residual", "fitted", "forecast", "lower95", "upper95")
TAIL_PER_FORECAST = 5           # history shown with the forecast, in forecast lengths
MIN_TAIL = 60


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    col = series.read_columns(csv_path, COLUMNS, "loki_arima")
    name = series_name("arima", csv_path)
    future = ~np.isfinite(col["mjd"])           # forecast rows are written without a time
    past = {k: v[~future] for k, v in col.items()}
    date = style.mjd_to_date(past["mjd"])
    left = past["residual"]
    # The model works on the series without its season, differenced if needed.
    past["modelled"] = past["fitted"] + left
    total = np.nanvar(past["modelled"])
    share = f", the fit explains {100 * (1 - np.nanvar(left) / total):.0f} % of the variance" \
        if total > 0 else ""

    fig, axes = series.stack(f"ARIMA model: {name}",
                             f"{series.span(date)}, {len(date):,} values{share}", 3, 8.2,
                             (1.2, 1.2, 1))
    a, b, c = axes
    series.raw_line(a, date, past["original"], "original")
    a.set_title("Original series")
    series.raw_line(b, date, past["modelled"], "modelled series")
    series.line(b, date, past["fitted"], "ARIMA fit", lw=0.8)
    b.set_title("Modelled series (season removed, differenced)")
    style.legend_above(b, 2)
    series.line(c, date, left, "", style.BLUE, 0.7)
    series.zero_line(c)
    c.set_title("Left by the model")
    for ax in axes:
        ax.set_ylabel("Value")
    series.finish_time(axes, date)
    yield "overview", fig

    if future.any():
        yield "forecast", _forecast(name, past, {k: v[future] for k, v in col.items()})
    if np.nanstd(left) > series.SAME:
        yield "correlogram", series.correlogram(
            f"Correlogram: {name}", "A good model leaves values inside the grey band",
            (("modelled series", past["modelled"]), ("left by the model", left)))
        yield "diagnostics", series.diagnostics(name, past["mjd"], left, "Left by the model")


def _forecast(name: str, past: dict, ahead: dict) -> Figure:
    n = len(ahead["forecast"])
    step = float(np.median(np.diff(past["mjd"])))
    last = float(past["mjd"][-1])
    t = style.mjd_to_date(last + step * np.arange(1, n + 1))
    tail = slice(-min(len(past["mjd"]), max(MIN_TAIL, TAIL_PER_FORECAST * n)), None)
    date = style.mjd_to_date(past["mjd"][tail])

    fig = style.figure(f"ARIMA forecast: {name}",
                       f"{series.plural(n, 'step')} ({series.duration(n * step)}) after "
                       f"{str(date[-1].astype('datetime64[s]')).replace('T', ' ')}, "
                       "in the units of the modelled series", 4.4)
    ax = fig.subplots()
    ax.plot(date, past["modelled"][tail], color=style.BLUE, lw=1.4, label="modelled series")
    ax.fill_between(t, ahead["lower95"], ahead["upper95"], color=style.ORANGE, alpha=0.2, lw=0,
                    label="95 % interval")
    ax.plot(t, ahead["forecast"], color=style.ORANGE, lw=2, label="forecast")
    ax.set_xlim(date[0], t[-1])
    ax.set_ylabel("Value")
    style.legend_above(ax, 3)
    style.date_axis(ax)
    return fig
