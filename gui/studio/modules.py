"""
Registry of LOKI programs shown as tiles, plus config/hint loading.

Each entry maps a tile to its binary (apps/<dir>/<exe>) and its default
configuration (config/<file>). Field hints (option lists, help text) come
from hints/common.json and hints/<id>.json.
"""

from __future__ import annotations

import json
import os
from dataclasses import asdict, dataclass
from typing import Dict, List, Optional

from .settings import Settings, is_windows

HINTS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "hints")

GROUPS = [
    ("timeseries", "Time series"),
    ("spatial", "Spatial analysis"),
    ("multivariate", "Multivariate"),
    ("geodesy", "Geodesy"),
    ("gnss", "GNSS"),
]


@dataclass(frozen=True)
class Module:
    id: str
    title: str
    group: str
    app_dir: str
    exe: str
    config: str
    description: str
    # Dotted path of the data file key set by the file picker ("" = none).
    input_key: str = "input.file"
    # Directory the data file path is relative to: "INPUT" or "" (the workspace).
    input_base: str = "INPUT"
    # Directory shown first in the file picker, relative to INPUT, if it exists.
    input_start: str = ""
    # Observation files: several can be picked, their headers give the day.
    rinex_input: bool = False


MODULES: List[Module] = [
    Module("outlier", "Outlier", "timeseries", "loki_outlier", "loki_outlier", "outlier.json",
           "Outlier detection (IQR, MAD, Z-score, hat matrix) and replacement."),
    Module("homogeneity", "Homogeneity", "timeseries", "loki_homogeneity", "homogenization",
           "homogenization.json", "Change points (Yao-Davis, SNHT, PELT, BOCPD) and adjustment."),
    Module("filter", "Filter", "timeseries", "loki_filter", "loki_filter", "filter.json",
           "Smoothing: moving average, EMA, kernel, LOESS, spline, Savitzky-Golay."),
    Module("regression", "Regression", "timeseries", "loki_regression", "loki_regression",
           "regression.json", "Linear, polynomial, harmonic, robust and nonlinear regression."),
    Module("stationarity", "Stationarity", "timeseries", "loki_stationarity", "loki_stationarity",
           "stationarity.json", "ADF, KPSS, Phillips-Perron and runs test."),
    Module("arima", "ARIMA", "timeseries", "loki_arima", "loki_arima", "arima.json",
           "ARIMA / seasonal ARIMA fitting and forecast."),
    Module("ssa", "SSA", "timeseries", "loki_ssa", "loki_ssa", "ssa.json",
           "Singular spectrum analysis."),
    Module("decomposition", "Decomposition", "timeseries", "loki_decomposition",
           "loki_decomposition", "decomposition.json", "Classical and STL decomposition."),
    Module("spectral", "Spectral", "timeseries", "loki_spectral", "loki_spectral",
           "spectral.json", "FFT, Lomb-Scargle periodogram, spectrogram."),
    Module("kalman", "Kalman", "timeseries", "loki_kalman", "loki_kalman", "kalman.json",
           "Kalman filter and smoother."),
    Module("qc", "Quality control", "timeseries", "loki_qc", "loki_qc", "qc.json",
           "Quality report: sampling, gaps, statistics, outliers, seasonality."),
    Module("clustering", "Clustering", "timeseries", "loki_clustering", "loki_clustering",
           "clustering.json", "k-means and DBSCAN clustering."),
    Module("simulate", "Simulate", "timeseries", "loki_simulate", "loki_simulate",
           "simulate.json", "Synthetic series (ARIMA, Kalman) and bootstrap."),
    Module("evt", "Extreme values", "timeseries", "loki_evt", "loki_evt", "evt.json",
           "GEV / GPD extreme value analysis and return levels."),
    Module("kriging", "Kriging", "spatial", "loki_kriging", "loki_kriging", "kriging.json",
           "Simple, ordinary and universal kriging."),
    Module("spline", "Spline", "timeseries", "loki_spline", "loki_spline", "spline.json",
           "B-spline fitting with cross-validation."),
    Module("spatial", "Spatial", "spatial", "loki_spatial", "loki_spatial", "spatial.json",
           "Gridded interpolation: kriging, RBF, natural neighbour.",
           input_key="spatial.input.file"),
    Module("multivariate", "Multivariate", "multivariate", "loki_multivariate",
           "loki_multivariate", "multivariate.json", "PCA, MSSA, CCA, LDA, VAR, factor analysis.",
           input_key=""),
    Module("transform", "Transform", "geodesy", "loki_transform", "loki_transform",
           "transform.json", "Coordinates between ECEF, geodetic, ENU, sphere and maps "
           "(UTM, LAEA, LCC), S-JTSK, Bpv heights, ITRF and ETRF, covariance.", input_key="transform.input.file"),
    Module("geodesy", "Geodetic problems", "geodesy", "loki_geodesy", "loki_geodesy",
           "geodesy.json", "Distances, azimuths and end points with accuracy, geodesics and "
           "loxodromes, areas of polygons.",
           input_key="geodesy.input.file"),
    Module("helmert", "Helmert", "geodesy", "loki_helmert", "loki_helmert", "helmert.json",
           "Shift, rotation and scale between two systems from identical points, with accuracy "
           "and a search for gross errors.", input_key="helmert.source.file"),
    Module("network", "Network adjustment", "geodesy", "loki_network", "loki_network",
           "network.json", "Levelling, horizontal and 3D networks by least squares: heights or "
           "coordinates, closures, error ellipses and a search for gross errors. Plan of a network "
           "before measuring.",
           input_key="network.observations.file"),
    Module("deformation", "Deformations", "geodesy", "loki_deformation", "loki_deformation",
           "deformation.json", "Movements of points between two epochs with a test of what really "
           "moved, the strain tensor of the area, sinking of the crust under a load, "
           "subsidence over a mine, the rotation of tectonic plates, and the tides of the Earth.", input_key="deformation.epoch1.file"),
    Module("sky", "Time and sky", "geodesy", "loki_sky", "loki_sky",
           "sky.json", "Sunrise, sunset and length of days, position of the Sun, conversion of "
           "time scales, and azimuth, latitude and longitude from measurements of the Sun.",
           input_key="sky.sun.file"),
    Module("orbit", "Satellite orbits", "geodesy", "loki_orbit", "loki_orbit",
           "orbit.json", "Track of a satellite on the map, passes over your place, Keplerian elements, "
           "how the forces change the orbit, slow changes by the equations of Lagrange, and the orbit "
           "determined from measured positions.",
           input_key="orbit.file"),
    Module("gnss", "GNSS", "gnss", "loki_gnss", "loki_gnss", "gnss.json",
           "GNSS processing: SPP and PPP.", input_key="gnss.obs_file", input_base="",
           input_start="GNSS/campaign", rinex_input=True),
    Module("gnss_qc", "GNSS quality control", "gnss", "loki_gnss_qc", "loki_gnss_qc", "gnss_qc.json",
           "Are the files good enough? Observations (missing data, interruptions, multipath), precise "
           "orbits and clocks (SP3, CLK), and messages of satellites (NAV) against them.", input_key="gnss.obs_file", input_base="",
           input_start="GNSS/campaign", rinex_input=True),
    Module("tropo", "Troposphere", "gnss", "loki_tropo", "loki_tropo", "tropo.json",
           "Delay of GNSS signals in the troposphere over a fixed station (ZTD, gradients), water vapour "
           "from it and the pressure, comparison with EUREF and CODE.", input_key="gnss.obs_file", input_base="",
           input_start="GNSS/campaign", rinex_input=True),
    Module("iono", "Ionosphere", "gnss", "loki_iono", "loki_iono", "iono.json",
           "Electrons in the ionosphere (TEC) over a GNSS station from two frequencies, the bias of the "
           "receiver, disturbances (ROTI), maps of TEC from several stations, comparison with the global "
           "maps of CODE.", input_key="gnss.obs_file", input_base="",
           input_start="GNSS/campaign", rinex_input=True),
]

BY_ID: Dict[str, Module] = {m.id: m for m in MODULES}


def get(module_id: str) -> Module:
    try:
        return BY_ID[module_id]
    except KeyError:
        raise KeyError(f"Unknown module '{module_id}'.") from None


def binary_path(m: Module, s: Settings) -> str:
    name = m.exe + (".exe" if is_windows() else "")
    return os.path.join(s.build_dir, "apps", m.app_dir, name).replace("\\", "/")


def default_config_path(m: Module, s: Settings) -> str:
    return os.path.join(s.loki_root, "config", m.config).replace("\\", "/")


def load_default_config(m: Module, s: Settings) -> dict:
    with open(default_config_path(m, s), encoding="utf-8") as f:
        return json.load(f)


def _read_hints(name: str) -> dict:
    path = os.path.join(HINTS_DIR, *name.split("/")) + ".json"
    if not os.path.isfile(path):
        return {}
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def hints(m: Module) -> dict:
    """Field hints keyed by dotted path.

    Layers, later ones win per field: generated from CONFIG_REFERENCE.md
    (hints/auto/, see gui/tools/make_hints.py), hand-written common.json,
    hand-written <id>.json.
    """
    out: dict = {}
    for layer in ("auto/" + m.id, "common", m.id):
        for key, h in _read_hints(layer).items():
            merged = dict(out.get(key, {}))
            merged.update(h)
            out[key] = merged
    return out


def describe(m: Module, s: Settings) -> dict:
    d = asdict(m)
    d["binary"] = binary_path(m, s)
    d["binary_found"] = os.path.isfile(d["binary"])
    d["config_path"] = default_config_path(m, s)
    return d


def catalogue(s: Settings) -> List[dict]:
    groups = []
    for gid, title in GROUPS:
        items = [describe(m, s) for m in MODULES if m.group == gid]
        groups.append({"id": gid, "title": title, "modules": items})
    return groups


def find(module_id: Optional[str]) -> Optional[Module]:
    return BY_ID.get(module_id or "")
