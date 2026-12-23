"""
Plots of loki_spectral, one for each CSV file it writes.

spectral_[dataset]_[parameter]_spectrum.csv:
    spectrum     power by period with the detected peaks, amplitude
spectral_[dataset]_[parameter]_spectrogram.csv:
    spectrogram  power by period and time
"""

from __future__ import annotations

from typing import Iterator, Tuple

import numpy as np
from matplotlib.colors import LogNorm
from matplotlib.figure import Figure
from matplotlib.ticker import FuncFormatter

from . import series, style
from .names import series_name, table_kind
from .table import Table

MAX_LABELS = 6
MIN_LABEL_DISTANCE = 0.055      # closer peaks (share of the axis) have overlapping labels


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("spectral", csv_path)
    if table_kind("spectral", csv_path) == "_spectrogram":
        yield "spectrogram", spectrogram(name, Table(
            csv_path, ("mjd", "frequency_cpd", "power"), "loki_spectral"))
    else:
        yield "spectrum", spectrum(name, Table(
            csv_path, ("frequency_cpd", "power", "amplitude", "peak_period_days"),
            "loki_spectral"))


def _plain(axis) -> None:
    axis.set_major_formatter(FuncFormatter(lambda v, _: f"{v:g}"))


def spectrum(name: str, t: Table) -> Figure:
    freq, power, amplitude = t["frequency_cpd"], t["power"], t["amplitude"]
    ok = freq > 0
    unit, size = series.lag_unit(1 / freq[ok].min() / 100)
    period = 1 / freq[ok] / size
    power, amplitude = power[ok], amplitude[ok]
    peaks = t["peak_period_days"] / size if "peak_period_days" in t else np.array([])
    method = {"fft": "FFT", "lomb_scargle": "Lomb-Scargle"}.get(t.label("method"),
                                                               t.label("method"))
    # A period has to fit in the series twice; longer ones only show its trend.
    top = min(period.max(), t.scalar("span_days") / size / 2)
    top = max(top, *peaks) if np.isfinite(top) else period.max()
    axis = np.log(top / period.min())
    strongest = f", strongest period {peaks[0]:.4g} {unit}" if len(peaks) else ""
    fig = style.figure(f"Spectrum: {name}",
                       f"{method}, {t.scalar('n_obs'):,.0f} values{strongest}", 6.6)
    a, b = fig.subplots(2, 1, sharex=True, height_ratios=(1.5, 1))
    shown = np.where((power > 0) & (period <= top), power, np.nan)
    amplitude = np.where(period <= top, amplitude, np.nan)
    i = style.envelope(np.log10(shown))
    a.plot(period[i], shown[i], color=style.BLUE, lw=0.8)
    a.set_yscale("log")
    a.set_title(f"Power, strongest periods in {unit}" if len(peaks) else "Power")
    a.set_ylabel("Power (log scale)")
    # Frequencies far below the noise would squeeze the interesting part.
    a.set_ylim(np.nanpercentile(shown, 2), np.nanmax(shown) * 8)

    labelled = []
    for p in peaks:
        k = int(np.argmin(np.abs(period - p)))
        a.plot(p, shown[k], ls="none", marker="o", ms=5, mfc=style.ORANGE, mec="white", mew=0.6)
        if len(labelled) < MAX_LABELS and all(
                abs(np.log(p / q)) > MIN_LABEL_DISTANCE * axis for q in labelled):
            labelled.append(p)
            a.annotate(f"{p:.4g}", (p, shown[k]), xytext=(0, 7), textcoords="offset points",
                       ha="center", fontsize=9, fontweight="bold")
    i = style.envelope(amplitude)
    b.plot(period[i], amplitude[i], color=style.BLUE, lw=1)
    b.set_title("Amplitude")
    b.set_ylabel("Amplitude")
    b.set_ylim(bottom=0)
    b.set_xscale("log")
    b.set_xlim(period.min(), top)
    b.set_xlabel(f"Period [{unit}], log scale")
    _plain(b.xaxis)
    return fig


def spectrogram(name: str, t: Table) -> Figure:
    freq = np.unique(t["frequency_cpd"])
    mjd = np.unique(t["mjd"])
    power = t["power"].reshape(len(mjd), len(freq))
    keep = freq > 0
    freq, power = freq[keep], power[:, keep]
    unit, size = series.lag_unit(1 / freq.min() / 10)
    # Cell borders half way between the values.
    f_edge = np.concatenate(([freq[0] - (freq[1] - freq[0]) / 2], (freq[:-1] + freq[1:]) / 2,
                             [freq[-1] + (freq[-1] - freq[-2]) / 2])) if len(freq) > 1 \
        else np.array([freq[0] * 0.9, freq[0] * 1.1])
    half = (mjd[1] - mjd[0]) / 2 if len(mjd) > 1 else 0.5
    t_edge = style.mjd_to_date(np.concatenate((mjd - half, [mjd[-1] + half])))

    fig = style.figure(f"Spectrogram: {name}",
                       f"{len(mjd)} windows, {len(freq)} periods from {1 / freq[-1] / size:.3g} "
                       f"to {1 / freq[0] / size:.3g} {unit}", 5.0)
    ax = fig.subplots()
    positive = power[power > 0]
    image = ax.pcolormesh(t_edge, 1 / f_edge / size, np.where(power > 0, power, np.nan).T,
                          cmap=style.SEQUENTIAL, rasterized=True,
                          norm=LogNorm(np.percentile(positive, 5), positive.max()))
    ax.set_yscale("log")
    _plain(ax.yaxis)
    ax.yaxis.set_minor_formatter(FuncFormatter(lambda v, _: f"{v:g}"))
    ax.set_ylabel(f"Period [{unit}], log scale")
    ax.grid(visible=False)
    style.date_axis(ax)
    style.colorbar(fig, image, ax, "Power (log scale)")
    return fig
