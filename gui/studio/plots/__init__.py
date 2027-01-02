"""
Static plots of LOKI results drawn with matplotlib from the output CSV files.

One module per LOKI program, its CSV files are described in PLOTTERS. A plotter module defines

    figures(csv_path) -> iterator of (plot type, matplotlib Figure)

and reuses style.py (look), series.py (CSV reading, common figures), table.py
(tables with columns of different length) and names.py (file names).

File names follow the LOKI convention [program]_[dataset]_[parameter]_[plottype].
matplotlib is optional: it is imported only when something is drawn, so LOKI
Studio starts without it. Everything runs in-process (no python subprocess),
because the packaged Studio has no python executable.
"""

from __future__ import annotations

import os
import threading
from typing import Dict, List, Tuple

from .names import PLOTTERS

FORMATS = ("png", "pdf", "svg", "eps")
DEFAULT_FORMAT = "png"
REQUIREMENTS = "requirements-plots.txt"     # in gui/


# Programs whose gnuplot plots were replaced by the Python ones, with all their plot
# flags. A flag missing in the config counts as switched on, so every one is listed.
_CORE_FLAGS = ("time_series", "comparison", "histogram", "acf", "pacf_plot", "qq_plot", "boxplot")
_OUTLIER_FLAGS = ("original_series", "adjusted_series", "homog_comparison", "deseasonalized",
                  "seasonal_overlay", "residuals_with_bounds", "outlier_overlay",
                  "leverage_plot")
GNUPLOT_REPLACED: Dict[str, Tuple[str, ...]] = {
    "homogeneity": (*_OUTLIER_FLAGS, "change_points", "shift_magnitudes", "correction_curve"),
    "outlier": _OUTLIER_FLAGS,
    "filter": ("filter_overlay", "filter_overlay_residuals", "filter_residuals",
               "filter_residuals_acf", "residuals_histogram", "residuals_qq"),
    "regression": ("regression_overlay", "regression_residuals", "regression_cdf_plot",
                   "regression_qq_bands", "regression_residual_acf", "regression_residual_hist",
                   "regression_influence", "regression_leverage"),
    "stationarity": (),
    "arima": ("arima_overlay", "arima_forecast", "arima_diagnostics"),
    "ssa": ("ssa_scree", "ssa_wcorr", "ssa_components", "ssa_reconstruction"),
    "decomposition": ("decomp_overlay", "decomp_panels", "decomp_diagnostics"),
    "spectral": ("spectral_psd", "spectral_peaks", "spectral_amplitude", "spectral_phase",
                 "spectral_spectrogram"),
    "kalman": ("kalman_overlay", "kalman_innovations", "kalman_gain", "kalman_uncertainty",
               "kalman_forecast", "kalman_diagnostics"),
    "qc": ("qc_coverage", "qc_histogram", "qc_acf"),
    "clustering": ("clustering_labels", "clustering_scatter", "clustering_silhouette"),
    "simulate": ("simulate_overlay", "simulate_envelope", "simulate_bootstrap_dist",
                 "simulate_acf_comparison"),
    "evt": ("evt_mean_excess", "evt_stability", "evt_return_levels", "evt_exceedances",
            "evt_gpd_fit"),
    "kriging": ("kriging_variogram", "kriging_predictions", "kriging_crossval"),
    "spline": ("spline_overlay", "spline_residuals", "spline_basis", "spline_knots", "spline_cv",
               "spline_diagnostics"),
    "spatial": ("spatial_heatmap", "spatial_scatter", "spatial_variogram", "spatial_crossval",
                "spatial_variance"),
    "multivariate": ("correlation_matrix", "ccf_heatmap", "pca_scree", "pca_biplot",
                     "pca_scores", "mssa_eigenvalues", "mssa_components", "var_coefficients",
                     "var_residuals", "granger_heatmap", "factor_loadings", "factor_heatmap",
                     "factor_scores", "cca_scores", "cca_correlations", "cca_scatter_pairs",
                     "lda_boundaries", "lda_projection", "lda_confusion", "mahalanobis_dist",
                     "mahalanobis_qq", "manova_eigenvalues", "manova_summary"),
    "geodesy": ("geod_distance_bar",),
    "transform": (),
    "helmert": (),
    "network": (),
    "deformation": (),
    "sky": (),
    "orbit": (),
    "gnss_qc": (),
    "tropo": (),
    "iono": (),
}
# loki_gnss has its own list of plots, gnss.figures, grouped by method.
_GNSS_FIGURES = {
    "satcount": False, "elevation": False, "skyplot_constellation": False,
    "skyplot_prn": False, "dop": False,
    "spp": dict.fromkeys(("clockbias", "residuals", "isb", "position_ecef", "position_error",
                          "position_scatter"), False),
    "ppp": dict.fromkeys(("position_error", "troposphere", "ambiguity", "clock_bias",
                          "diagnostics"), False),
    "rtk": dict.fromkeys(("position_error", "baseline_length"), False),
}

# matplotlib settings are global, so only one thread draws at a time.
_LOCK = threading.Lock()


def is_input(program: str, name: str) -> bool:
    """True if the program's plots are drawn from the CSV file with this name."""
    return program in PLOTTERS and PLOTTERS[program].match(name)


def without_gnuplot(program: str, config: dict) -> dict:
    """Copy of the config with the gnuplot plots off, or the config itself.

    The config is returned unchanged when the program still needs gnuplot or when
    the Python plots cannot be drawn: the user must not end up without any plot.
    """
    if program not in (*GNUPLOT_REPLACED, "gnss") or missing_packages():
        return config
    if program == "gnss":
        return {**config, "gnss": {**_section(config, "gnss"), "figures": _GNSS_FIGURES}}
    section = _section(config, "plots")
    own = dict.fromkeys(GNUPLOT_REPLACED[program], False)
    enabled = dict.fromkeys((*_section(section, "enabled"), *_CORE_FLAGS), False)
    # Some programs read their own flags from "enabled", others directly from "plots".
    return {**config, "plots": {**section, **own, "enabled": {**enabled, **own}}}


def _section(config: dict, key: str) -> dict:
    value = config.get(key)
    return value if isinstance(value, dict) else {}


def missing_packages() -> str:
    """Empty when plots can be drawn, else the reason."""
    try:
        import matplotlib  # noqa: F401
        import numpy  # noqa: F401
    except ImportError as exc:
        return str(exc)
    return ""


def _plotter(program: str):
    # A plain import, so that PyInstaller finds the modules.
    from . import (arima, clustering, decomposition, deformation, evt, filter, geodesy, gnss, gnss_qc, iono,
                   helmert, homogeneity, kalman, kriging, multivariate, network, orbit, outlier, qc, regression,
                   simulate, sky, spatial, spectral, spline, ssa, stationarity, transform, tropo)
    modules = (arima, clustering, decomposition, deformation, evt, filter, geodesy, gnss, gnss_qc, iono,
               helmert, homogeneity, kalman, kriging, multivariate, network, orbit, outlier, qc, regression,
               simulate, sky, spatial, spectral, spline, ssa, stationarity, transform, tropo)
    for module in modules:
        if module.__name__.rpartition(".")[2] == program:
            return module
    raise ValueError(f"No Python plots for program '{program}'.")


def render(program: str, csv_path: str, out_dir: str, fmt: str = DEFAULT_FORMAT) -> List[str]:
    """Draw all plots of one CSV file and return the paths of the images."""
    if fmt not in FORMATS:
        raise ValueError(f"Unknown plot format '{fmt}', use one of: {', '.join(FORMATS)}.")
    plotter = _plotter(program)
    from . import style

    stem = os.path.splitext(os.path.basename(csv_path))[0]
    name = PLOTTERS[program].series_name(stem)
    os.makedirs(out_dir, exist_ok=True)
    paths = []
    with _LOCK, style.context():
        for plot_type, fig in plotter.figures(csv_path):
            path = os.path.join(out_dir, f"{program}_{name}_{plot_type}.{fmt}").replace("\\", "/")
            fig.savefig(path, format=fmt)
            paths.append(path)
    return paths
