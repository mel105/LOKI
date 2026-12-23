"""
Plots of loki_multivariate, one group for each table it writes
(multivariate_[dataset]_[table].csv):

    channels     channels, correlation
    ccf          ccf
    pca          pca, pca_scores
    mssa         mssa
    var          var (coefficients and Granger causality), var_residuals
    factor       factor, factor_scores
    cca          cca
    lda          lda
    mahalanobis  mahalanobis
    manova       manova
"""

from __future__ import annotations

from typing import Iterator, Sequence, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name, table_kind
from .table import Table

PROGRAM = "loki_multivariate"
MAX_PANELS = 12
MAX_POINTS = 5000
WIDE = 20                       # range of distances that needs a log scale


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("multivariate", csv_path)
    draw, required = _TABLES[table_kind("multivariate", csv_path)]
    yield from draw(name, Table(csv_path, required, PROGRAM))


def _panels(title: str, subtitle: str, mjd: np.ndarray,
            rows: Sequence[Tuple[str, np.ndarray]]) -> Figure:
    """Time series below each other, one colour because the title names them."""
    rows = rows[:MAX_PANELS]
    date = style.mjd_to_date(mjd)
    fig, axes = series.stack(title, subtitle, len(rows), 1.2 + 1.45 * len(rows))
    for ax, (what, y) in zip(axes, rows):
        series.line(ax, date, y, "", style.BLUE, 0.9)
        ax.set_title(what)
    series.finish_time(axes, date)
    return fig


def _explained(ax, share: np.ndarray, title: str) -> None:
    k = np.arange(1, len(share) + 1)
    ax.bar(k, share, width=0.65, color=style.BLUE)
    ax.plot(k, np.cumsum(share), color=style.ORANGE, lw=2, marker="o", ms=4)
    ax.set_ylim(0, 105)
    ax.set_title(title)
    ax.set_xlabel("Component")
    ax.set_ylabel("Share of variance [%]")
    ax.grid(axis="x", visible=False)
    if len(share) <= 15:
        ax.set_xticks(k)


def _loadings(fig: Figure, ax, t: Table, title: str, prefix: str) -> None:
    m = np.column_stack(t.numbered("loading_"))
    # Fixed scale of a correlation, wider only when the loadings need it.
    limit = max(1.0, float(np.nanmax(np.abs(m))))
    image = style.heatmap(ax, m, [f"{prefix}{k + 1}" for k in range(m.shape[1])],
                          t.text("channel"), style.DIVERGING, -limit, limit, ".2f")
    ax.set_title(title)
    style.colorbar(fig, image, ax, "Loading")


def _thin(n: int) -> slice:
    return slice(None, None, max(1, n // MAX_POINTS))


def channels(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    names = [n for n in t.names if n != "mjd"]
    data = [t[n] for n in names]
    date = style.mjd_to_date(t["mjd"])
    yield "channels", _panels(f"Channels: {name}",
                              f"{series.span(date)}, {len(date):,} common epochs, "
                              f"{series.plural(len(names), 'channel')}", t["mjd"],
                              list(zip(names, data)))
    if len(names) < 2:
        return
    x = np.column_stack(data)
    x = x[np.isfinite(x).all(axis=1)]
    with np.errstate(invalid="ignore", divide="ignore"):
        r = np.corrcoef(x, rowvar=False)
    n = len(names)
    size = min(9.0, 2.6 + 0.62 * n)
    fig = style.figure(f"Correlation of the channels: {name}",
                       "1 = move together, \N{MINUS SIGN}1 = move against each other, 0 = no "
                       "linear relation", size)
    ax = fig.subplots()
    image = style.heatmap(ax, r, names, names, style.DIVERGING, -1, 1, ".2f" if n <= 12 else "")
    if n > 5:
        ax.tick_params(axis="x", rotation=30)
    style.colorbar(fig, image, ax, "Correlation")
    yield "correlation", fig


def ccf(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    lag = t["lag"]
    curves = t.numbered("ccf_")
    a, b = t.text("channel_a"), t.text("channel_b")
    limit = t.scalar("threshold")
    peak = [int(np.nanargmax(np.abs(c))) for c in curves]
    order = sorted(range(len(curves)), key=lambda k: -abs(curves[k][peak[k]]))[:MAX_PANELS]
    cols = min(3, len(order))
    rows = (len(order) + cols - 1) // cols
    fig = style.figure(f"Cross-correlation: {name}",
                       ("Strongest pairs first. " if len(order) > 1 else "")
                       + "Orange: strongest lag. Grey band: not different from zero",
                       1.0 + 2.1 * rows)
    axes = fig.subplots(rows, cols, sharex=True, sharey=True, squeeze=False)
    for ax, k in zip(axes.ravel(), order):
        at = peak[k]
        ax.axhspan(-limit, limit, color=style.GRID, lw=0)
        series.zero_line(ax)
        ax.plot(lag, curves[k], color=style.BLUE, lw=1.6)
        ax.plot(lag[at], curves[k][at], marker="o", ms=7, mfc=style.ORANGE, mec="white")
        ax.set_title(f"{a[k]} and {b[k]}\nlag {lag[at]:.0f}: {curves[k][at]:.2f}".replace(
            "-", "\N{MINUS SIGN}"), fontsize=9.5)
        ax.set_ylim(-1.05, 1.05)
    for ax in axes.ravel()[len(order):]:
        ax.set_visible(False)
    for ax in axes[-1]:
        ax.set_xlabel("Lag [samples]")
    yield "ccf", fig


def pca(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    share = 100 * t["explained"]
    scores = t.numbered("score_")
    n_ch = len(t.text("channel"))
    fig = style.figure(f"Principal components: {name}",
                       f"The first {min(2, len(share))} components hold "
                       f"{share[:2].sum():.1f} % of the variance", max(4.4, 2.0 + 0.45 * n_ch))
    a, b = fig.subplots(1, 2, width_ratios=(1, 1.3))
    _explained(a, share, "Share (line: cumulative)")
    _loadings(fig, b, t, "Channels in each component", "PC")
    yield "pca", fig

    yield "pca_scores", _panels(
        f"Principal components in time: {name}", f"{series.plural(len(scores), 'component')}",
        t["mjd"], [(f"PC{k + 1}   ({share[k]:.3g} %)", s) for k, s in enumerate(scores)])


def mssa(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    share = 100 * t["explained"]
    parts = t.numbered("rc_")[:MAX_PANELS]
    date = style.mjd_to_date(t["mjd"])
    fig = style.figure(f"MSSA: {name}",
                       f"Window {t.scalar('window'):.0f} samples, oscillations and trends "
                       "common to all channels", 3.2 + 1.35 * len(parts))
    axes = fig.subplots(len(parts) + 1, 1, height_ratios=(2.0,) + (1,) * len(parts))
    _explained(axes[0], share, "Share of each component (line: cumulative)")
    for k, y in enumerate(parts):
        ax = axes[k + 1]
        series.line(ax, date, y, "", style.BLUE, 0.9)
        ax.set_title(f"Component {k + 1}   ({share[k]:.3g} %)")
        ax.set_xlim(date[0], date[-1])
        if k < len(parts) - 1:
            ax.tick_params(labelbottom=False)
    style.date_axis(axes[-1])
    yield "mssa", fig


def var(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    names = t.text("channel")
    n, order = len(names), int(t.scalar("order"))
    coef = np.zeros((order, n, n))
    index = tuple(t[c].astype(int) - 1 for c in ("coef_lag", "coef_to", "coef_from"))
    coef[index] = t["coef"]
    sides = 2 if "granger_p" in t else 1
    fig = style.figure(f"Vector autoregression: {name}",
                       f"VAR({order}): each channel predicted from the last {order} values of "
                       "all channels", max(4.4, 2.4 + 0.5 * n))
    axes = fig.subplots(1, sides, squeeze=False)[0]
    first = coef[0]
    limit = float(np.nanmax(np.abs(first))) or 1.0
    # Coefficients between channels with different units differ by many orders.
    fmt = "" if n > 8 else ".0f" if limit >= 100 else ".2f"
    image = style.heatmap(axes[0], first, names, names, style.DIVERGING, -limit, limit, fmt)
    axes[0].set_title("Coefficients of the previous value")
    axes[0].set_ylabel("Predicted channel")
    axes[0].set_xlabel("Predicting channel")
    axes[0].tick_params(axis="x", rotation=30)
    style.colorbar(fig, image, axes[0], "Coefficient")
    if sides == 2:
        p = np.full((n, n), np.nan)
        p[t["granger_to"].astype(int) - 1, t["granger_from"].astype(int) - 1] = t["granger_p"]
        # 1 to 10 zeros behind the decimal point; smaller p-values look the same.
        strength = np.clip(-np.log10(np.maximum(p, 1e-300)), 0, 10)
        image = style.heatmap(axes[1], strength, names, [""] * n, style.SEQUENTIAL, 0, 10)
        yes = np.zeros((n, n), dtype=bool)
        yes[t["granger_to"].astype(int) - 1, t["granger_from"].astype(int) - 1] = \
            t["granger_significant"] > 0
        for i, j in zip(*np.nonzero(yes)):
            axes[1].text(j, i, "yes", ha="center", va="center", fontsize=9,
                         color="white" if strength[i, j] > 4 else style.INK)
        axes[1].set_title('Granger test ("yes" = improves the prediction)')
        axes[1].set_xlabel("Predicting channel")
        axes[1].tick_params(axis="x", rotation=30)
        style.colorbar(fig, image, axes[1], "\N{MINUS SIGN}log10 of the p-value")
    yield "var", fig

    yield "var_residuals", _panels(f"VAR residuals: {name}",
                                   "What the model did not predict", t["mjd"],
                                   list(zip(names, t.numbered("residual_"))))


def factor(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    names = t.text("channel")
    fig = style.figure(f"Factor analysis: {name}",
                       f"Rotation: {t.label('rotation')}. Communality = share of the channel "
                       "explained by the factors", max(4.0, 2.0 + 0.45 * len(names)))
    a, b = fig.subplots(1, 2, width_ratios=(1.4, 1))
    _loadings(fig, a, t, "Channels in each factor", "F")
    c = t["communality"]
    bars = b.barh(names, c, height=0.6, color=style.BLUE)
    b.bar_label(bars, [f"{v:.2f}" for v in c], padding=4)
    b.invert_yaxis()
    b.set_xlim(0, 1.18 * max(1.0, float(np.nanmax(c))))
    b.grid(axis="y", visible=False)
    b.set_title("Communality")
    yield "factor", fig
    scores = t.numbered("score_")
    yield "factor_scores", _panels(f"Factors in time: {name}",
                                   series.plural(len(scores), "factor"), t["mjd"],
                                   [(f"Factor {k + 1}", s) for k, s in enumerate(scores)])


def cca(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    x, y, r = t.numbered("x_"), t.numbered("y_"), t["correlation"]
    n = min(3, len(x))
    fig = style.figure(f"Canonical correlation: {name}",
                       "Combinations of the two groups of channels that are most alike",
                       4.4)
    axes = fig.subplots(1, n + 1, width_ratios=(0.9,) + (1,) * n)
    bars = axes[0].bar(np.arange(1, len(r) + 1), r, width=0.6, color=style.BLUE)
    axes[0].bar_label(bars, [f"{v:.2f}" for v in r], padding=3)
    axes[0].set_ylim(0, 1.1)
    axes[0].set_xticks(np.arange(1, len(r) + 1))
    axes[0].grid(axis="x", visible=False)
    axes[0].set_title("Correlation")
    axes[0].set_xlabel("Pair")
    pick = _thin(len(x[0]))
    for k in range(n):
        ax = axes[k + 1]
        ax.plot(x[k][pick], y[k][pick], ls="none", marker="o", ms=2.4, color=style.BLUE, mew=0,
                alpha=0.5, rasterized=True)
        ax.set_title(f"Pair {k + 1}   (r = {r[k]:.2f})")
        ax.set_xlabel("First group")
        ax.set_ylabel("Second group")
    yield "cca", fig


def lda(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    score = t.numbered("ld_")
    true, predicted = t["true_label"].astype(int), t["predicted_label"].astype(int)
    classes = np.unique(np.concatenate((true, predicted)))
    fig = style.figure(f"Discriminant analysis: {name}",
                       f"{t.label('method')}, {100 * t.scalar('accuracy'):.1f} % of the epochs "
                       "classified correctly", 4.8)
    a, b = fig.subplots(1, 2, width_ratios=(1.4, 1))
    if len(score) >= 2:
        for k, c in enumerate(classes):
            w = np.flatnonzero(true == c)
            w = w[_thin(len(w))]
            a.plot(score[0][w], score[1][w], ls="none", marker="o", ms=3, mew=0,
                   color=style.CATEGORICAL[k % len(style.CATEGORICAL)], label=style.minus(f"class {c}"),
                   rasterized=True)
        a.set_ylabel("Second discriminant")
    elif score:
        edges = np.histogram_bin_edges(score[0], bins=50)
        for k, c in enumerate(classes):
            a.hist(score[0][true == c], bins=edges, histtype="step", lw=2,
                   color=style.CATEGORICAL[k % len(style.CATEGORICAL)], label=style.minus(f"class {c}"))
        a.set_ylabel("Number of epochs")
    a.set_xlabel("First discriminant")
    a.set_title("Classes")
    style.legend_above(a, min(5, len(classes)))
    n = len(classes)
    count = np.zeros((n, n))
    np.add.at(count, (np.searchsorted(classes, true), np.searchsorted(classes, predicted)), 1)
    labels = [style.minus(str(c)) for c in classes]
    style.heatmap(b, count, labels, labels, style.SEQUENTIAL, 0, count.max(),
                  ",.0f" if n <= 10 else "")
    b.set_title("Number of epochs")
    b.set_xlabel("Predicted class")
    b.set_ylabel("True class")
    yield "lda", fig


def mahalanobis(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    d2, bad, limit = t["distance2"], t["outlier"] > 0, t.scalar("threshold")
    date = style.mjd_to_date(t["mjd"])
    fig = style.figure(f"Multivariate outliers: {name}",
                       f"{int(bad.sum()):,} of {len(d2):,} epochs above the limit, "
                       f"{t.scalar('n_channels'):.0f} channels together", 4.6)
    a, b = fig.subplots(1, 2, width_ratios=(1.8, 1))
    d = np.sqrt(np.maximum(d2, 0))
    for w, color, label in ((~bad, "#6aabf1", "normal"), (bad, style.ORANGE, "outlier")):
        a.plot(date[w], d[w], ls="none", marker="o", ms=2.4, color=color, mew=0, label=label,
               rasterized=True)
    a.axhline(np.sqrt(limit), color=style.INK, lw=1.2, ls=(0, (4, 3)))
    # Gross errors can be thousands of times farther than the limit.
    wide = d.max() > WIDE * np.sqrt(limit)
    if wide:
        a.set_yscale("log")
    else:
        a.set_ylim(bottom=0)
    a.set_xlim(date[0], date[-1])
    a.set_title("Distance from the centre (dashed: limit)")
    a.set_ylabel("Mahalanobis distance" + (", log scale" if wide else ""))
    style.legend_above(a, 2)
    style.date_axis(a)
    q = np.sort(d2)
    p = (np.arange(1, len(q) + 1) - 0.5) / len(q)
    expected = _chi2_quantile(p, t.scalar("n_channels"))
    if wide:
        b.set_xscale("log")
        b.set_yscale("log")
    b.plot(expected[[0, -1]], expected[[0, -1]], color=style.INK_SOFT, lw=1.2)
    b.plot(expected, q, ls="none", marker="o", ms=2.6, color=style.BLUE, mew=0, rasterized=True)
    b.set_title("Compared with normal data")
    b.set_xlabel("Expected squared distance")
    b.set_ylabel("Squared distance")
    yield "mahalanobis", fig


def _chi2_quantile(p: np.ndarray, k: float) -> np.ndarray:
    """Quantile of the chi-square distribution (integrated density, no SciPy)."""
    top = k + 12 * np.sqrt(2 * k) + 30
    # Square-root spacing: the density is steep near zero for few channels.
    x = top * np.linspace(0, 1, 20001)[1:] ** 2
    log_density = (k / 2 - 1) * np.log(x) - x / 2
    density = np.exp(log_density - log_density.max())
    steps = np.diff(np.concatenate(([0.0], x)))
    cdf = np.cumsum(density * steps)
    return np.interp(p, cdf / cdf[-1], x)


def manova(name: str, t: Table) -> Iterator[Tuple[str, Figure]]:
    names = t.text("channel")
    means = np.column_stack(t.numbered("mean_"))
    p = t.scalar("wilks_p")
    fig = style.figure(f"MANOVA: {name}",
                       f"Do the groups differ? Wilks' lambda {t.scalar('wilks_lambda'):.3g}, "
                       f"p-value {'below 0.001' if p < 0.001 else format(p, '.3f')}",
                       max(4.2, 2.0 + 0.45 * len(names)))
    a, b = fig.subplots(1, 2, width_ratios=(1.7, 1))
    limit = float(np.nanmax(np.abs(means))) or 1.0
    image = style.heatmap(a, means, [f"group {k + 1}" for k in range(means.shape[1])], names,
                          style.DIVERGING, -limit, limit, ".2f")
    a.set_title("Mean of each channel in each group")
    style.colorbar(fig, image, a, "Mean")
    e = t["eigenvalue"]
    bars = b.bar(np.arange(1, len(e) + 1), e, width=0.6, color=style.BLUE)
    b.bar_label(bars, [f"{v:.3g}" for v in e], padding=3)
    b.set_xticks(np.arange(1, len(e) + 1))
    b.margins(y=0.12)
    b.grid(axis="x", visible=False)
    b.set_title("Separation of the groups")
    b.set_xlabel("Direction")
    b.set_ylabel("Eigenvalue")
    yield "manova", fig


_TABLES = {
    "_channels": (channels, ("mjd",)),
    "_ccf": (ccf, ("lag", "ccf_1", "channel_a", "channel_b", "threshold")),
    "_pca": (pca, ("mjd", "score_1", "explained", "channel", "loading_1")),
    "_mssa": (mssa, ("mjd", "rc_1", "explained", "window")),
    "_var": (var, ("mjd", "residual_1", "channel", "coef", "order")),
    "_factor": (factor, ("mjd", "score_1", "channel", "loading_1", "communality")),
    "_cca": (cca, ("mjd", "x_1", "y_1", "correlation")),
    "_lda": (lda, ("true_label", "predicted_label", "accuracy")),
    "_mahalanobis": (mahalanobis, ("mjd", "distance2", "outlier", "threshold", "n_channels")),
    "_manova": (manova, ("eigenvalue", "channel", "mean_1", "wilks_p")),
}
