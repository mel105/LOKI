"""Which CSV files each program writes, and the series name inside their names."""

from __future__ import annotations

import os
from dataclasses import dataclass
from typing import Dict, Tuple


@dataclass(frozen=True)
class CsvNames:
    """How a program names the CSV files its plots are drawn from."""

    prefix: str = ""
    suffixes: Tuple[str, ...] = ("",)

    def match(self, name: str) -> bool:
        stem, ext = os.path.splitext(name)
        return (ext.lower() == ".csv" and stem.startswith(self.prefix)
                and stem.endswith(self.suffixes))

    def suffix(self, stem: str) -> str:
        return next((x for x in self.suffixes if x and stem.endswith(x)), "")

    def series_name(self, stem: str) -> str:
        """[dataset]_[parameter] part of a file name without extension."""
        stem = stem[:len(stem) - len(self.suffix(stem))]
        return stem[len(self.prefix):] if stem.startswith(self.prefix) else stem


PLOTTERS: Dict[str, CsvNames] = {
    "homogeneity": CsvNames(prefix="homogeneity_"),
    "outlier": CsvNames(suffixes=("_outlier", "_hat_matrix")),
    "filter": CsvNames(prefix="filter_"),
    "regression": CsvNames(suffixes=("_regression", "_prediction", "_regression_influence")),
    "stationarity": CsvNames(suffixes=("_stationarity",)),
    "arima": CsvNames(suffixes=("_arima",)),
    "ssa": CsvNames(suffixes=("_ssa", "_ssa_components")),
    "decomposition": CsvNames(prefix="decomposition_"),
    "spectral": CsvNames(prefix="spectral_", suffixes=("_spectrum", "_spectrogram")),
    "kalman": CsvNames(prefix="kalman_", suffixes=("_filter",)),
    "qc": CsvNames(prefix="qc_", suffixes=("_flags",)),
    "clustering": CsvNames(prefix="clustering_", suffixes=("_features",)),
    "simulate": CsvNames(prefix="simulate_", suffixes=("_envelope", "_summary")),
    "evt": CsvNames(prefix="evt_", suffixes=("_pot", "_block_maxima")),
    "kriging": CsvNames(suffixes=("_kriging_predictions", "_kriging_variogram",
                                  "_kriging_crossval")),
    "spline": CsvNames(suffixes=("_spline_fit", "_spline_cv")),
    "spatial": CsvNames(prefix="spatial_", suffixes=("_grid", "_variogram", "_cv")),
    "multivariate": CsvNames(prefix="multivariate_", suffixes=(
        "_channels", "_ccf", "_pca", "_mssa", "_var", "_factor", "_cca", "_lda",
        "_mahalanobis", "_manova")),
    "geodesy": CsvNames(prefix="geodesy_", suffixes=("_distances", "_direct", "_lines", "_line_points", "_polygon")),
    "transform": CsvNames(prefix="transform_", suffixes=("_points", "_covariance")),
    "helmert": CsvNames(prefix="helmert_", suffixes=("_points", "_parameters")),
    "network": CsvNames(prefix="network_", suffixes=("_points", "_observations", "_closures", "_covariance", "_positions", "_measurements")),
    "deformation": CsvNames(prefix="deformation_", suffixes=("_points", "_strain", "_map", "_distance",
                                                             "_ground", "_history", "_stations", "_poles",
                                                             "_tide", "_globe")),
    "sky": CsvNames(prefix="sky_", suffixes=("_ut1", "_sun", "_days", "_paths",
                                               "_azimuth", "_position")),
    "orbit": CsvNames(prefix="orbit_", suffixes=("_fit", "_track", "_passes", "_sky", "_lagrange")),
    "gnss_qc": CsvNames(prefix="gnss_qc_", suffixes=("_epochs", "_tracking", "_signals", "_directions",
                                                     "_orbits", "_elements", "_clocks", "_navigation")),
    "iono": CsvNames(prefix="iono_", suffixes=("_vertical", "_signals", "_grid", "_points", "_check")),
    "tropo": CsvNames(prefix="tropo_", suffixes=("_epochs", "_intervals", "_weather",
                                                   "_map", "_stations", "_times", "_check", "_points")),
    "gnss": CsvNames(prefix="gnss_", suffixes=(
        "_satcount", "_sky", "_spp_epochs", "_spp_errors", "_spp_satellites", "_spp_isb",
        "_ppp_epochs", "_ppp_errors", "_ppp_satellites", "_ppp_trajectory")),
}


def series_name(program: str, csv_path: str) -> str:
    return PLOTTERS[program].series_name(os.path.splitext(os.path.basename(csv_path))[0])


def table_kind(program: str, csv_path: str) -> str:
    """Suffix of the file name that says which table it is, e.g. "_pca"."""
    return PLOTTERS[program].suffix(os.path.splitext(os.path.basename(csv_path))[0])
