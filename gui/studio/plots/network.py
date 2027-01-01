"""
Plots of loki_network.

network_[dataset]_points.csv:
    network_map       points and measured lines, with the closures of the loops
    height_accuracy   standard deviations of the adjusted heights
network_[dataset]_observations.csv:
    corrections       corrections of the measurements with their accuracy
network_[dataset]_closures.csv:
    closures          closures of loops and lines with their limits
network_[dataset]_covariance.csv:
    correlation       correlations of the adjusted heights or coordinates
network_[dataset]_positions.csv (horizontal network, network in space):
    plan              points with error ellipses and measured lines
    spatial_accuracy  standard deviations to the east, north and up (only in space)
network_[dataset]_measurements.csv (horizontal network, network in space):
    residuals         corrections divided by their accuracy
    reliability       redundancy and influence of errors that are not detected
The same tables of a plan (network.task "plan") have the expected accuracy and no corrections.
"""

from __future__ import annotations

import textwrap
from typing import Dict, Iterator, List, Tuple

import numpy as np
from matplotlib.figure import Figure

from . import style
from .ellipses import error_ellipses, length_unit, plan_axes
from .names import series_name, table_kind
from .table import Table, sibling

CONFIDENCE = 1.96   # standard deviations of a 95 % interval
MAX_LABELS = 40
MAX_SIGHTS = 70     # measurements with their names
WEAK = 0.3          # redundancy under which an error is hard to find
MAX_LOOPS = 25      # loops with the closure written in the map
ROOM = 1.6          # height of the plot of corrections relative to the good ones
BEND = 0.18         # curvature of the second line between the same points
GOOD, BAD, LEFT = "ok", "SUSPICIOUS", "left out"
PLANNED, UNCHECKED = "planned", "cannot be tested"
ROLES = (("fixed", "fixed height", "^", style.INK, 11),
         ("weighted", "known height with accuracy", "^", "white", 11),
         ("new", "adjusted height", "o", style.BLUE, 7))


def figures(csv_path: str) -> Iterator[Tuple[str, Figure]]:
    name = series_name("network", csv_path)
    kind = table_kind("network", csv_path)
    if kind == "_points":
        t = Table(csv_path, ("point", "role", "x_m", "y_m", "height_m", "sigma_m"), "loki_network")
        lines = sibling(csv_path, "_points", "_observations")
        if lines:
            yield "network_map", network_map(name, t, _observations(lines),
                                             sibling(csv_path, "_points", "_closures"))
        yield "height_accuracy", height_accuracy(name, t)
    elif kind == "_observations":
        yield "corrections", corrections(name, _observations(csv_path))
    elif kind == "_closures":
        yield "closures", closures(name, _closures(csv_path))
    elif kind == "_positions":
        t = Table(csv_path, ("point", "role", "x_m", "y_m", "ellipse_a_m"), "loki_network")
        lines = sibling(csv_path, "_positions", "_measurements")
        if lines:
            yield "plan", plan(name, t, _measurements(lines))
        if "sigma_up_m" in t:
            yield "spatial_accuracy", spatial_accuracy(name, t)
    elif kind == "_measurements":
        t = _measurements(csv_path)
        if "correction" in t:
            yield "residuals", residuals(name, t)
        yield "reliability", reliability(name, t)
    else:
        t = Table(csv_path, ("point_1", "point_2", "covariance_m2", "correlation"), "loki_network")
        if 1 < len(set(t.text("point_1"))) <= MAX_LABELS:
            yield "correlation", correlation(name, t)


def _observations(path: str) -> Table:
    return Table(path, ("from", "to", "sigma_m", "correction_m", "sigma_correction_m", "test"),
                 "loki_network")


def _measurements(path: str) -> Table:
    return Table(path, ("type", "station", "target", "second_target", "sigma_correction",
                        "redundancy", "influence_m", "test"), "loki_network")


def _closures(path: str) -> Table:
    return Table(path, ("type", "route", "closure_m", "limit_m"), "loki_network")


def _count(n: int, noun: str) -> str:
    return f"{n} {noun}{'' if n == 1 else 's'}"


def _verdicts(t: Table) -> str:
    test = t.text("test")
    if PLANNED in test:
        unchecked = test.count(UNCHECKED)
        return (_count(len(test), "planned measurement")
                + (f", {unchecked} not checked by the others" if unchecked else ""))
    parts = [_count(len(test), "measurement")]
    if BAD in test:
        parts.append(f"{test.count(BAD)} suspicious")
    if LEFT in test:
        parts.append(f"{test.count(LEFT)} left out")
    return ", ".join(parts)


def _schematic(names: List[str], lines: Table) -> Tuple[np.ndarray, np.ndarray]:
    """Positions that keep the lengths of the lines as well as possible (classical scaling)."""
    index = {p: i for i, p in enumerate(names)}
    d = np.full((len(names), len(names)), np.inf)
    np.fill_diagonal(d, 0.0)
    for a, b, s in zip(lines.text("from"), lines.text("to"), lines["sigma_m"]):
        i, k = index[a], index[b]
        d[i, k] = d[k, i] = min(d[i, k], s * s)
    for k in range(len(names)):
        d = np.minimum(d, d[:, k, None] + d[None, k, :])
    d[np.isinf(d)] = 1.5 * d[np.isfinite(d)].max()      # parts that are not connected
    middle = np.eye(len(names)) - 1.0 / len(names)
    values, vectors = np.linalg.eigh(-0.5 * middle @ d ** 2 @ middle)
    xy = vectors[:, -2:] * np.sqrt(np.maximum(values[-2:], 0.0))
    return xy[:, 1], xy[:, 0]


def _draw_points(ax, t: Table, x: np.ndarray, y: np.ndarray, roles) -> None:
    points, role = t.text("point"), np.array(t.text("role"))
    for key, label, marker, color, size in roles:
        mine = role == key
        if mine.any():
            ax.plot(x[mine], y[mine], ls="none", marker=marker, ms=size, mfc=color, zorder=3,
                    mec=style.INK if color == "white" else "white", mew=1.0, label=label)
    if len(points) <= MAX_LABELS:
        for p, px, py in zip(points, x, y):
            ax.annotate(p, (px, py), xytext=(8, 7), textcoords="offset points", fontsize=9,
                        fontweight="bold", zorder=4,
                        bbox={"boxstyle": "round,pad=0.1", "fc": "white", "ec": "none", "alpha": 0.7})


def network_map(name: str, t: Table, lines: Table, closures_path: str) -> Figure:
    points = t.text("point")
    x, y = t["x_m"], t["y_m"]
    schematic = not (np.isfinite(x).all() and np.isfinite(y).all())
    if schematic:
        x, y = _schematic(points, lines)
    south = t.label("axes") == "yx" and not schematic
    at = {p: (px, py) for p, px, py in zip(points, x, y)}

    note = "schematic, some points have no plan coordinates" if schematic else ""
    shown = _closures(closures_path) if closures_path else None
    loops = [] if shown is None else [i for i, k in enumerate(shown.text("type")) if k == "loop"]
    if 0 < len(loops) <= MAX_LOOPS:
        note = ", ".join(filter(None, ("numbers in the loops are their closures in mm", note)))
    fig = style.figure(f"Levelling network: {name}",
                       f"{_count(len(points), 'point')}, {_verdicts(lines)}"
                       + (f"; {note}" if note else ""), 7.0)
    ax = fig.subplots()

    # Only the first line of each kind gets a label for the legend.
    looks = {GOOD: ("measured line", style.BLUE, 1.6, "-"),
             BAD: ("suspicious", style.ORANGE, 3.0, "-"),
             LEFT: ("left out", style.ORANGE, 2.0, (0, (4, 3)))}
    seen: Dict[frozenset, int] = {}
    for a, b, test in zip(lines.text("from"), lines.text("to"), lines.text("test")):
        _, color, width, dash = looks.get(test, looks[GOOD])
        pair = frozenset((a, b))
        order = seen[pair] = seen.get(pair, -1) + 1
        # The bend must not depend on the direction of the measurement.
        first, last = sorted((a, b))
        bend = BEND * ((order + 1) // 2) * (1 if order % 2 else -1)
        ax.annotate("", at[last], at[first],
                    arrowprops={"arrowstyle": "-", "color": color, "lw": width, "ls": dash,
                                "shrinkA": 0, "shrinkB": 0,
                                "connectionstyle": f"arc3,rad={bend}"}, zorder=2)
    tests = set(lines.text("test"))
    for key, (label, color, width, dash) in looks.items():
        if key in tests:
            ax.plot([], [], color=color, lw=width, ls=dash, label=label)
    _draw_points(ax, t, x, y, ROLES)
    if shown is not None and 0 < len(loops) <= MAX_LOOPS:
        value, limit = shown["closure_m"], shown["limit_m"]
        for i in loops:
            corners = [at[p] for p in shown.text("route")[i].split(" - ")[:-1] if p in at]
            if len(corners) < 3:
                continue
            over = abs(value[i]) > limit[i]
            ax.annotate(style.minus(f"{1000 * value[i]:+.1f}"), np.mean(corners, axis=0),
                        ha="center", va="center", fontsize=9, zorder=4,
                        fontweight="bold" if over else "normal",
                        color=style.ORANGE if over else style.INK_SOFT)
    ax.margins(0.08)
    ax.set_aspect(1.0, adjustable="datalim")
    if schematic:
        ax.set_xticks([])
        ax.set_yticks([])
        ax.grid(visible=False)
    else:
        plan_axes(ax, south)
    fig.legend(loc="outside lower center", ncols=6)
    return fig


def _name_ticks(ax, names: List[str], what: str) -> None:
    """Names under the bars, or only a description when there are too many of them."""
    if len(names) > MAX_LABELS:
        ax.set_xlabel(what)
        return
    turn = max(map(len, names)) * len(names) > 110
    ax.set_xticks(np.arange(len(names)), names, rotation=90 if turn else 0)


def height_accuracy(name: str, t: Table) -> Figure:
    free = np.flatnonzero(np.array(t.text("role")) != "fixed")
    sigma = t["sigma_m"][free]
    unit, label = length_unit(np.max(sigma))
    fig = style.figure(f"Accuracy of the heights: {name}",
                       f"Standard deviations, mean {np.mean(sigma) / unit:.3g} {label}, "
                       f"largest {np.max(sigma) / unit:.3g} {label} "
                       f"({t.text('point')[free[np.argmax(sigma)]]})", 4.4)
    ax = fig.subplots()
    ax.bar(np.arange(len(free)), sigma / unit, width=0.7, color=style.BLUE)
    ax.set_ylabel(f"Sigma [{label}]")
    ax.grid(axis="x", visible=False)
    _name_ticks(ax, [t.text("point")[i] for i in free], "Point, in the order of the table")
    return fig


def corrections(name: str, t: Table) -> Figure:
    value = t["correction_m"]
    band = CONFIDENCE * t["sigma_correction_m"]
    test = np.array(t.text("test"))
    left, bad = test == LEFT, test == BAD
    top = max(np.max(np.abs(value[~left]), initial=0.0), np.max(band[~left], initial=0.0))
    unit, label = length_unit(top)
    # A large error of a measurement left out would flatten the others.
    edge = ROOM * top if left.any() and np.max(np.abs(value)) > ROOM * top > 0 else np.inf
    fig = style.figure(f"Corrections of the measurements: {name}",
                       f"{_verdicts(t)}; adjusted minus measured, the band is where 95 % of the "
                       "corrections should be", 4.8)
    ax = fig.subplots()
    at = np.arange(len(value))
    many = len(value) > MAX_LABELS
    height = np.minimum(band, edge)
    ax.bar(at, 2 * height / unit, bottom=-height / unit, width=1.0 if many else 0.7,
           color=style.BAND)
    ax.axhline(0, color="#b5b5b5", lw=0.8)
    for mine, color, marker, text in ((~left & ~bad, style.BLUE, "o", ""),
                                      (bad, style.ORANGE, "o", "suspicious"),
                                      (left, style.ORANGE, "X", "left out")):
        if mine.any():
            ax.plot(at[mine], np.clip(value[mine], -edge, edge) / unit, ls="none", marker=marker,
                    ms=3 if many and not text else 7, color=color, label=text or None)
    for i in np.flatnonzero(np.abs(value) > edge):
        ax.annotate(style.minus(f"{value[i] / unit:.1f}"), (at[i], np.sign(value[i]) * edge / unit),
                    xytext=(8, 0), textcoords="offset points", va="center", fontsize=9,
                    color=style.ORANGE)
    ax.use_sticky_edges = False         # room under and above the bands
    ax.autoscale_view()
    ax.set_ylabel(f"Correction [{label}]")
    ax.grid(axis="x", visible=False)
    _name_ticks(ax, [f"{a}\n{b}" for a, b in zip(t.text("from"), t.text("to"))],
                "Measurement, in the order of the file")
    if left.any() or bad.any():
        fig.legend(loc="outside lower center", ncols=2)
    return fig


def plan(name: str, t: Table, m: Table) -> Figure:
    x, y = t["x_m"], t["y_m"]
    at = {p: (px, py) for p, px, py in zip(t.text("point"), x, y)}
    spatial = "sigma_up_m" in t
    planned = "task" in t and t.label("task") == "plan"
    title = "network in space" if spatial else "horizontal network"
    fig = style.figure(f"{'Plan of a ' + title if planned else title.capitalize()}: {name}",
                       f"{_count(len(x), 'point')}, {_verdicts(m)}"
                       + ("; free network" if t.label("datum") == "free" else ""), 7.0)
    ax = fig.subplots()

    # A line of the map can have several measurements; the worst one gives its look.
    rank = {UNCHECKED: 2} if planned else {LEFT: 1, BAD: 2}
    lines: Dict[Tuple[str, str], int] = {}
    vectors = set()
    for kind, a, b, c, test in zip(m.text("type"), m.text("station"), m.text("target"),
                                   m.text("second_target"), m.text("test")):
        for end in (b, c) if kind == "angle" else (b,):
            pair = (min(a, end), max(a, end))
            lines[pair] = max(lines.get(pair, 0), rank.get(test, 0))
            if kind == "vector":
                vectors.add(pair)
    looks = (("planned line" if planned else "measured line", style.RAW, 1.3, "-"),
             ("a measurement left out", style.ORANGE, 2.0, (0, (4, 3))),
             ("nothing checks a measurement" if planned else "suspicious", style.ORANGE, 2.6, "-"))
    for (a, b), level in sorted(lines.items(), key=lambda item: item[1]):
        _, color, width, dash = looks[level]
        if (a, b) in vectors:
            ax.plot(*zip(at[a], at[b]), color=style.CATEGORICAL[2], lw=4.5, alpha=0.35, zorder=1)
        ax.plot(*zip(at[a], at[b]), color=color, lw=width, ls=dash, zorder=1.5)
    for level, (label, color, width, dash) in enumerate(looks):
        if level in lines.values():
            ax.plot([], [], color=color, lw=width, ls=dash, label=label)
    if vectors:
        ax.plot([], [], color=style.CATEGORICAL[2], lw=4.5, alpha=0.35, label="vector")
    text = error_ellipses(ax, t, x, y, degrees=False)
    if text:
        ax.plot([], [], color=style.ORANGE, lw=1.4, label=text)
    _draw_points(ax, t, x, y, (("fixed", "fixed point", "^", style.INK, 10),
                               ("weighted", "known point with accuracy", "^", "white", 10),
                               ("new", "new point" if planned else "adjusted point", "o",
                                style.BLUE, 5)))
    ax.margins(0.08)
    ax.set_aspect(1.0, adjustable="datalim")
    plan_axes(ax, t.label("axes") == "yx")
    if spatial and t.label("origin") == "middle":
        ax.set_xlabel("East from the middle of the network [m]")
        ax.set_ylabel("North from the middle of the network [m]")
    fig.legend(loc="outside lower center", ncols=4)
    return fig


def spatial_accuracy(name: str, t: Table) -> Figure:
    parts = [(label, t[f"sigma_{key}_m"]) for key, label in
             (("east", "east"), ("north", "north"), ("up", "height"))]
    shown = np.flatnonzero(sum(v for _, v in parts) > 0)        # fixed points have no errors
    largest = [np.max(v[shown], initial=0.0) for _, v in parts]
    unit, label = length_unit(max(largest))
    planned = "task" in t and t.label("task") == "plan"
    fig = style.figure(f"{'Expected accuracy' if planned else 'Accuracy'} of the coordinates: {name}",
                       "Standard deviations, largest "
                       + ", ".join(f"{key} {v / unit:.2g} {label}" for (key, _), v in zip(parts, largest)),
                       4.6)
    ax = fig.subplots()
    colors = [c for c in style.CATEGORICAL if c != style.ORANGE]
    at = np.arange(len(shown))
    for i, (key, v) in enumerate(parts):
        ax.bar(at + 0.27 * (i - 1), v[shown] / unit, width=0.24, color=colors[i], label=key)
    ax.set_ylabel(f"Sigma [{label}]")
    ax.grid(axis="x", visible=False)
    _name_ticks(ax, [t.text("point")[i] for i in shown], "Point, in the order of the table")
    fig.legend(loc="outside lower center", ncols=3)
    return fig


def _measurement_ticks(ax, m: Table) -> None:
    short = {"direction": "dir", "distance": "dist", "angle": "ang", "bearing": "brg",
             "vector": "vec", "zenith": "zen", "height": "hgt", "azimuth": "az"}
    names = [f"{short.get(k, k)} {a}-{b}" for k, a, b in
             zip(m.text("type"), m.text("station"), m.text("target"))]
    if len(names) > MAX_SIGHTS:
        ax.set_xlabel("Measurement, in the order of the file")
    else:
        ax.set_xticks(np.arange(len(names)), names, rotation=90, fontsize=8)


def residuals(name: str, m: Table) -> Figure:
    test = np.array(m.text("test"))
    kinds = np.array(m.text("type"))
    parts = [(m["correction"], m["sigma_correction"])]
    parts += [(m[f"correction_{k}"], m[f"sigma_correction_{k}"]) for k in (2, 3)
              if f"correction_{k}" in m]
    ratio = np.array([np.divide(v, s, out=np.full(len(v), np.nan), where=s > 0) for v, s in parts])
    shown = np.nanmax(np.abs(np.where(test == LEFT, np.nan, ratio)), initial=CONFIDENCE)
    edge = max(ROOM * shown, 4.0)
    fig = style.figure(f"Corrections of the measurements: {name}",
                       f"{_verdicts(m)}; corrections divided by their standard deviation, 95 % "
                       "should be in the band", 5.2)
    ax = fig.subplots()
    at = np.arange(len(test))
    ax.axhspan(-CONFIDENCE, CONFIDENCE, color=style.BAND, lw=0)
    ax.axhline(0, color="#b5b5b5", lw=0.8)
    bad, left = test == BAD, test == LEFT
    for i, kind in enumerate(dict.fromkeys(kinds)):
        mine = (kinds == kind) & ~bad & ~left
        color = [c for c in style.CATEGORICAL if c != style.ORANGE][i]
        for k, v in enumerate(ratio):
            ax.plot(at[mine], v[mine], ls="none", marker="o", ms=5, color=color,
                    label=None if k else kind)
    for mine, marker, label in ((bad, "o", "suspicious"), (left, "X", "left out")):
        if mine.any():
            for k, v in enumerate(ratio):
                ax.plot(at[mine], np.clip(v[mine], -edge, edge), ls="none", marker=marker, ms=8,
                        color=style.ORANGE, label=None if k else label)
    for v in ratio:
        for i in np.flatnonzero(np.abs(np.nan_to_num(v)) > edge):
            ax.annotate(style.minus(f"{v[i]:.1f}"), (at[i], np.sign(v[i]) * edge), xytext=(8, 0),
                        textcoords="offset points", va="center", fontsize=9, color=style.ORANGE)
    ax.set_ylabel("Correction / sigma")
    ax.grid(axis="x", visible=False)
    ax.margins(x=0.01)
    _measurement_ticks(ax, m)
    fig.legend(loc="outside lower center", ncols=7)
    return fig


def reliability(name: str, m: Table) -> Figure:
    used = np.array(m.text("test")) != LEFT
    redundancy = np.where(used, m["redundancy"], np.nan)
    influence = m["influence_m"]
    unit, label = length_unit(np.nanmax(influence, initial=0.0))
    unchecked = used & np.isnan(influence)
    weak = int(np.count_nonzero((redundancy < WEAK) & ~unchecked))
    notes = [f"{_count(weak, 'measurement')} with redundancy under {WEAK:g}, an error there is hard "
             "to find"] if weak else []
    if unchecked.any():
        notes.append(f"{_count(int(unchecked.sum()), 'measurement')} without any check (bands)")
    power = m.scalar("power")
    fig = style.figure(f"Reliability of the network: {name}",
                       "; ".join(notes) or
                       f"All measurements have redundancy over {WEAK:g}, errors can be found", 6.6)
    top, bottom = fig.subplots(2, 1, sharex=True)
    at = np.arange(len(used))
    top.bar(at, redundancy, width=0.7,
            color=[style.ORANGE if r < WEAK else style.BLUE for r in redundancy])
    top.axhline(WEAK, color=style.INK_SOFT, lw=0.9, ls="--")
    top.set_ylim(0, 1)
    top.set_title("Redundancy: share of an error that its correction shows")
    bottom.bar(at, influence / unit, width=0.7, color=style.BLUE)
    bottom.set_title(f"Shift of a point by the smallest error that the test finds (with {100 * power:g} %)")
    bottom.set_ylabel(f"[{label}]")
    for ax in (top, bottom):
        # An empty place would look like an error that does no harm.
        for i in np.flatnonzero(unchecked):
            ax.axvspan(i - 0.5, i + 0.5, color=style.ORANGE, alpha=0.25, lw=0)
        ax.grid(axis="x", visible=False)
        ax.margins(x=0.01)
    _measurement_ticks(bottom, m)
    return fig


def closures(name: str, t: Table) -> Figure:
    value, limit = t["closure_m"], t["limit_m"]
    kind = t.text("type")
    unit, label = length_unit(max(np.max(np.abs(value)), np.max(limit)))
    over = np.abs(value) > limit
    summary = [_count(kind.count("loop"), "loop")]
    if "line" in kind:
        summary.append(_count(kind.count("line"), "line") + " between known heights")
    fig = style.figure(f"Closures: {name}",
                       f"{', '.join(summary)}, {int(over.sum())} over the limit; the band is the "
                       "allowed closure", 4.8)
    ax = fig.subplots()
    at = np.arange(len(value))
    ax.bar(at, 2 * limit / unit, bottom=-limit / unit, width=0.8, color=style.BAND)
    ax.bar(at, value / unit, width=0.4,
           color=[style.ORANGE if o else style.BLUE for o in over])
    ax.axhline(0, color="#b5b5b5", lw=0.8)
    ax.use_sticky_edges = False
    ax.autoscale_view()
    ax.set_ylabel(f"Closure [{label}]")
    ax.grid(axis="x", visible=False)
    if len(value) <= MAX_LOOPS:
        width = max(8, 110 // len(value))
        ax.set_xticks(at, [f"{k}\n{textwrap.fill(r, width, max_lines=4, placeholder=' ...')}"
                           for k, r in zip(kind, t.text("route"))], fontsize=8)
    else:
        ax.set_xlabel("Loop or line, in the order of the protocol")
    return fig


def correlation(name: str, t: Table) -> Figure:
    points = list(dict.fromkeys(t.text("point_1")))
    index = {p: i for i, p in enumerate(points)}
    matrix = np.full((len(points), len(points)), np.nan)
    for a, b, r in zip(t.text("point_1"), t.text("point_2"), t["correlation"]):
        matrix[index[a], index[b]] = matrix[index[b], index[a]] = r
    fig = style.figure(f"Correlation of the results: {name}",
                       "A high value: both results have mostly the same error, their difference "
                       "is more accurate than each of them", max(4.8, min(9.0, 0.42 * len(points))))
    ax = fig.subplots()
    image = style.heatmap(ax, matrix, points, points, style.DIVERGING, -1.0, 1.0,
                          ".2f" if len(points) <= 16 else "")
    if len(points) > 16:
        ax.tick_params(axis="x", rotation=90)
    style.colorbar(fig, image, ax, "Correlation")
    return fig
