"""
Plots of loki_clustering, drawn from clustering_[dataset]_[parameter]_features.csv:

    overview    series coloured by cluster, cluster of each epoch
    features    features used by the clustering against each other
    silhouette  how well each value fits its cluster, size of the clusters
"""

from __future__ import annotations

from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import series, style
from .names import series_name
from .table import Table

NOISE = -1
MAX_SILHOUETTE = 2000           # distances of all pairs are needed
MAX_POINTS = 8000
MAX_FEATURES = 4
MAX_LEGEND = 6


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("clustering", csv_path)
    t = Table(csv_path, ("mjd", "value", "label"), "loki_clustering")
    label = t["label"].astype(int)
    names: Dict[int, str] = {}
    if "cluster" in t:
        names = {int(c): n for c, n in zip(t["cluster"], t.text("name")) if n}
    for c in np.unique(label):
        names.setdefault(int(c), "noise" if c == NOISE else f"cluster {c}")
    names[NOISE] = "noise"
    yield "overview", overview(name, t, label, names)
    z = [n for n in t.names if n.startswith("z_")]
    x = np.column_stack([t[n] for n in z]) if z else t["value"][:, None]
    if len(z) >= 2:
        yield "features", features(name, x, [n[2:] for n in z], label, names)
    if len(np.unique(label[label != NOISE])) >= 2:
        yield "silhouette", silhouette(name, x, label, names)


def _color(c: int) -> str:
    return style.RAW if c == NOISE else style.CATEGORICAL[c % len(style.CATEGORICAL)]


def overview(name: str, t: Table, label: np.ndarray, names: Dict[int, str]) -> Figure:
    date = style.mjd_to_date(t["mjd"])
    clusters = [int(c) for c in np.unique(label)]
    n = sum(c != NOISE for c in clusters)
    noise = int((label == NOISE).sum())
    method = {"kmeans": "k-means", "dbscan": "DBSCAN"}.get(t.label("method").lower(),
                                                          t.label("method"))
    fig, (a, b) = series.stack(f"Clusters: {name}",
                               f"{method}, {series.span(date)}, {len(date):,} values, "
                               f"{series.plural(n, 'cluster')}, {noise:,} values without a "
                               "cluster", 2, 5.6, (2.6, 1))
    ms = 2.2 if len(date) > 3000 else 3.5
    for c in clusters:
        w = label == c
        a.plot(date[w], t["value"][w], ls="none", marker="o", ms=ms, color=_color(c), mew=0,
               label=names[c], rasterized=True)
        b.plot(date[w], np.full(w.sum(), clusters.index(c)), ls="none", marker="|", ms=9,
               mew=0.8, color=_color(c), rasterized=True)
    a.set_title("Series coloured by cluster")
    a.set_ylabel("Value")
    if len(clusters) <= MAX_LEGEND:      # the panel below names the colours as well
        style.legend_above(a, len(clusters))
    b.set_yticks(range(len(clusters)), [names[c] for c in clusters])
    b.set_ylim(-0.6, len(clusters) - 0.4)
    b.set_title("Cluster in time")
    series.finish_time((a, b), date)
    return fig


def features(name: str, x: np.ndarray, what: List[str], label: np.ndarray,
             names: Dict[int, str]) -> Figure:
    n = min(MAX_FEATURES, x.shape[1])
    pairs = [(i, j) for i in range(n) for j in range(i + 1, n)]
    cols = min(3, len(pairs))
    rows = (len(pairs) + cols - 1) // cols
    fig = style.figure(f"Cluster features: {name}",
                       "Features are normalized to mean 0 and standard deviation 1",
                       1.0 + 3.6 * rows)
    pick = np.arange(0, len(x), max(1, len(x) // MAX_POINTS))
    axes = fig.subplots(rows, cols, squeeze=False).ravel()
    for ax, (i, j) in zip(axes, pairs):
        for c in np.unique(label):
            w = pick[label[pick] == c]
            ax.plot(x[w, i], x[w, j], ls="none", marker="o", ms=2.8, mew=0, color=_color(int(c)),
                    label=names[int(c)], rasterized=True)
        ax.set_xlabel(what[i])
        ax.set_ylabel(what[j])
    for ax in axes[len(pairs):]:
        ax.set_visible(False)
    # The legend is wider than one panel: it must not push the panels apart.
    axes[cols - 1].set_title(" ")
    style.legend_above(axes[cols - 1], min(MAX_LEGEND, len(np.unique(label))))
    axes[cols - 1].get_legend().set_in_layout(False)
    return fig


def _silhouettes(x: np.ndarray, label: np.ndarray) -> np.ndarray:
    """Silhouette of each row: 1 = far from other clusters, below 0 = closer to another."""
    clusters = np.unique(label)
    member = label[:, None] == clusters[None, :]
    count = member.sum(axis=0)
    total = np.empty((len(x), len(clusters)))
    for i, row in enumerate(x):
        total[i] = np.sqrt(((x - row) ** 2).sum(axis=1)) @ member
    own = member.argmax(axis=1)
    at = np.arange(len(x))
    a = total[at, own] / np.maximum(count[own] - 1, 1)
    other = total / count
    other[at, own] = np.inf
    b = other.min(axis=1)
    top = np.maximum(a, b)
    return np.where((count[own] > 1) & (top > 0), (b - a) / np.where(top > 0, top, 1), 0.0)


def silhouette(name: str, x: np.ndarray, label: np.ndarray, names: Dict[int, str]) -> Figure:
    use = np.flatnonzero((label != NOISE) & np.isfinite(x).all(axis=1))
    sampled = len(use) > MAX_SILHOUETTE
    if sampled:
        use = np.random.default_rng(0).choice(use, MAX_SILHOUETTE, replace=False)
    s = _silhouettes(x[use], label[use])
    clusters = [int(c) for c in np.unique(label) if c != NOISE]
    fig = style.figure(f"Silhouettes: {name}",
                       f"Mean {s.mean():.2f}"
                       + (f", from {MAX_SILHOUETTE:,} randomly chosen values" if sampled else "")
                       + ". 1 = clear cluster, below 0 = closer to another cluster", 4.6)
    a, b = fig.subplots(1, 2, width_ratios=(1.7, 1))
    y = 0
    gap = max(1, len(use) // 50)
    ticks: Dict[int, float] = {}
    for c in clusters:
        v = np.sort(s[label[use] == c])[::-1]
        a.fill_betweenx(np.arange(y, y + len(v)), 0, v, color=_color(c), lw=0, step="mid")
        if len(v) >= 0.03 * len(use):      # names of tiny clusters would overlap
            ticks[c] = y + len(v) / 2
        y += len(v) + gap
    a.axvline(s.mean(), color=style.INK, lw=1.1, ls=(0, (4, 3)))
    a.axvline(0, color=style.INK_SOFT, lw=0.9)
    a.set_yticks(list(ticks.values()), [names[c] for c in ticks])
    a.invert_yaxis()
    a.grid(axis="y", visible=False)
    a.set_title("Silhouette of each value (dashed: mean)")
    a.set_xlabel("Silhouette")
    every = clusters + ([NOISE] if (label == NOISE).any() else [])
    count = [int((label == c).sum()) for c in every]
    bars = b.barh(range(len(every)), count, height=0.6, color=[_color(c) for c in every])
    b.bar_label(bars, [f"{n:,}" for n in count], padding=4)
    b.set_yticks(range(len(every)), [names[c] for c in every])
    b.invert_yaxis()
    b.set_xlim(0, 1.25 * max(count))
    b.grid(axis="y", visible=False)
    b.set_title("Size of the clusters")
    b.set_xlabel("Number of values")
    return fig
