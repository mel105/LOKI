"""Tests of the Python plots (studio.plots). Skipped when matplotlib is missing."""

import json
import math
import os
import re
import sys
import tempfile
import time
import unittest
from unittest import mock

GUI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, GUI)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from studio import modules as mods  # noqa: E402
from studio import plots  # noqa: E402
from studio.runner import Run  # noqa: E402
from test_studio import make_settings  # noqa: E402

HEADER = "mjd;original;seasonal;deseasonalized;adjusted;flag;change_point"
N_DAYS = 6 * 365
BREAK = 1000
SHIFT = 2.0
OUTLIER = 500
GAP = range(1500, 1520)
NAME = "homogeneity_TEST_col_3.csv"


def write_csv(path: str, adjust: bool = True, seasonal: bool = True) -> None:
    """Daily series, break of +2 at row 1000, one replaced outlier, one filled gap."""
    rows = [HEADER]
    for i in range(N_DAYS):
        s = 5 * math.sin(2 * math.pi * i / 365.25) if seasonal else 0.0
        level = SHIFT if i >= BREAK else 0.0
        resid = 0.3 * math.sin(i * 1.7) + level
        orig = s + resid + (9.0 if i == OUTLIER else 0.0)
        adj = orig + ((SHIFT - level) if adjust else 0.0)
        cell = "-nan(ind)" if i in GAP else f"{orig:.10f}"      # as printed on Windows
        rows.append(f"{50000 + i}.0;{cell};{s:.10f};{resid:.10f};{adj:.10f};0;{int(i == BREAK)}")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(rows) + "\n")


@unittest.skipIf(plots.missing_packages(), "matplotlib is not installed")
class HomogeneityPlotsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.csv = os.path.join(self.dir, NAME)

    def names(self, fmt="png"):
        paths = plots.render("homogeneity", self.csv, self.dir, fmt)
        for p in paths:
            self.assertGreater(os.path.getsize(p), 1000, p)
        return [os.path.basename(p) for p in paths]

    def test_values_read_from_csv(self):
        from studio.plots import homogeneity
        write_csv(self.csv)
        r = homogeneity.load(self.csv)
        self.assertEqual(r.name, "TEST_col_3")
        self.assertEqual(str(r.date[0])[:10], "1995-10-10")     # MJD 50000
        self.assertEqual(r.cps.tolist(), [BREAK])
        self.assertAlmostEqual(r.shifts[0], SHIFT, places=6)
        self.assertEqual(r.replaced.nonzero()[0].tolist(), [OUTLIER])

    def test_shift_without_adjustment(self):
        from studio.plots import homogeneity
        write_csv(self.csv, adjust=False)
        r = homogeneity.load(self.csv)
        self.assertFalse(r.corrected)
        self.assertAlmostEqual(r.shifts[0], SHIFT, places=2)
        self.assertIn("homogeneity_TEST_col_3_segments.png", self.names())

    def test_all_plots_in_every_format(self):
        write_csv(self.csv)
        for fmt in plots.FORMATS:
            self.assertEqual(self.names(fmt), [f"homogeneity_TEST_col_3_{k}.{fmt}" for k in (
                "overview", "segments", "season", "outliers", "diagnostics")])

    def test_no_season_plot_without_seasonal_component(self):
        write_csv(self.csv, seasonal=False)
        self.assertNotIn("homogeneity_TEST_col_3_season.png", self.names())

    def test_wrong_file_is_refused(self):
        with open(self.csv, "w", encoding="utf-8") as f:
            f.write("mjd;value\n1;2\n")
        with self.assertRaisesRegex(ValueError, "missing columns: original"):
            self.names()

    def test_envelope_keeps_extremes_and_gaps(self):
        import numpy as np
        from studio.plots import style
        y = np.sin(np.arange(50000) / 50.0)
        y[1234], y[40000] = 9.0, -9.0
        y[20000:21000] = np.nan
        i = style.envelope(y, 1000)
        self.assertLessEqual(len(i), 1002)
        self.assertTrue({1234, 40000} <= set(i.tolist()))
        self.assertTrue(np.isnan(y[i]).any())

    def test_studio_draws_after_a_run_and_lists_them_first(self):
        s = make_settings(self.dir)
        run = Run(mods.get("homogeneity"), s, {"plots": {"output_format": "svg"}})
        csv_dir = os.path.join(s.workspace, "OUTPUT", "CSV")
        img_dir = os.path.join(s.workspace, "OUTPUT", "IMG")
        os.makedirs(csv_dir)
        os.makedirs(img_dir)
        path = os.path.join(csv_dir, NAME)
        write_csv(path)
        with open(os.path.join(img_dir, "core_TEST_acf.svg"), "w") as f:
            f.write("<svg/>")
        run._draw_plots([{"name": NAME, "path": path}])
        run.status, run.finished = "done", time.time()
        images = [f["name"] for f in run.snapshot()["outputs"]["images"]]
        self.assertEqual(len(images), 6)
        self.assertEqual(images[0], "homogeneity_TEST_col_3_overview.svg")
        self.assertEqual(images[-1], "core_TEST_acf.svg")


def write_outlier_csv(path: str, hat: bool = False, seasonal: bool = True,
                      flagged=(OUTLIER, 900, 901)) -> None:
    """Daily series with outliers of +9, replaced by the undisturbed value."""
    rows = ["mjd;original;residual;cleaned;seasonal;"
            + ("leverage;threshold;" if hat else "") + "outlier_flag"]
    for i in range(N_DAYS):
        s = 5 * math.sin(2 * math.pi * i / 365.25) if seasonal else 0.0
        base = 0.3 * math.sin(i * 1.7)
        out = i in flagged
        resid = base + (9.0 if out else 0.0)
        lev = f"{'nan' if i < 5 else (0.5 if out else 0.1)};0.2;" if hat else ""
        rows.append(f"{50000 + i}.0;{s + resid:.10f};{resid:.10f};{s + base:.10f};{s:.10f};"
                    f"{lev}{int(out)}")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(rows) + "\n")


@unittest.skipIf(plots.missing_packages(), "matplotlib is not installed")
class OutlierPlotsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name

    def types(self, name, **kwargs):
        path = os.path.join(self.dir, name)
        write_outlier_csv(path, **kwargs)
        prefix = "outlier_TEST_col_3_"
        names = [os.path.basename(p) for p in plots.render("outlier", path, self.dir)]
        self.assertTrue(all(n.startswith(prefix) for n in names), names)
        return [n[len(prefix):-len(".png")] for n in names]

    def test_standard_methods(self):
        self.assertEqual(self.types("TEST_col_3_outlier.csv"),
                         ["overview", "detail", "counts", "season", "diagnostics"])

    def test_hat_matrix(self):
        self.assertEqual(self.types("TEST_col_3_hat_matrix.csv", hat=True),
                         ["overview", "detail", "counts", "hat_matrix", "season", "diagnostics"])

    def test_nothing_found_and_no_seasonal_component(self):
        self.assertEqual(self.types("TEST_col_3_outlier.csv", seasonal=False, flagged=()),
                         ["overview", "diagnostics"])

    def test_detail_windows_do_not_overlap(self):
        from studio.plots import outlier
        path = os.path.join(self.dir, "TEST_col_3_outlier.csv")
        write_outlier_csv(path)
        picked = outlier._largest(outlier.load(path))
        self.assertEqual(len(picked), 2)
        self.assertEqual(picked[0], OUTLIER)
        self.assertIn(picked[1], (900, 901))


N = 300
MJD = [50000 + i / 4 for i in range(N)]


def wave(k: int = 1, n: int = N) -> list:
    return [math.sin(0.07 * k * i) + 0.2 * math.sin(i * i + k) for i in range(n)]


def small(n: int, start: float = 1.0, step: float = 1.0) -> list:
    return [start + step * i for i in range(n)]


def orbit_track():
    """Two revolutions of a low satellite, half of each in the shadow."""
    import numpy as np
    n = 60
    hours = np.arange(n) / 20
    angle = 2 * np.pi * hours / 1.5
    return {
        "local": [f"2027-06-21 0{int(h)}:{int(h * 60) % 60:02d}:00.000" for h in hours],
        "mjd_local": 61577 + hours / 24, "hours": hours, "latitude_deg": 51 * np.sin(angle),
        "longitude_deg": (150 * hours + 180) % 360 - 180, "height_km": 400 + 10 * np.sin(angle),
        "sunlit": (np.sin(angle) > 0).astype(int), "a_km": [6790] * n, "e": [0.001] * n,
        "inclination_deg": [51.6] * n, "node_deg": (1 - hours) % 360, "perigee_deg": [30] * n,
        "up_km": hours, "along_km": 5 * hours, "across_km": -hours, "flattening_km": 5 * hours,
        "moon_km": hours / 100, "satellite": ["A"], "model": ["SGP4"], "time_zone": ["CET"]}


def orbit_passes():
    """The second pass goes over midnight and can be seen."""
    nan = float("nan")
    return {
        "satellite": ["A", "B"], "rise_mjd": [61577.5, 61577.998], "set_mjd": [61577.504, 61578.002],
        "visible_from_mjd": [nan, 61577.999], "visible_to_mjd": [nan, 61578.001],
        "top_elevation_deg": [85, 20], "min_elevation_deg": [10], "site": ["X"], "time_zone": ["CET"]}


def orbit_fit():
    """The ellipse does not fit at all, one position is suspicious and one far one is left out."""
    import numpy as np
    n = 20
    hours, nan = np.arange(n) / 2, float("nan")
    up = 0.1 * np.sin(hours)
    up[5], up[9] = 0.4, 500.0
    used = [0 if i == 9 else 1 for i in range(n)]
    return {
        "mjd_local": 61577 + hours / 24, "hours": hours, "up_m": up, "along_m": 0.1 * np.cos(hours),
        "across_m": [0.0] * n, "used": used, "suspicious": [1 if i == 5 else 0 for i in range(n)],
        "ellipse_m": [nan] * n, "flattening_m": [200.0] * n, "sunlight_m": np.where(used, 0.1, nan),
        "model": ["ellipse", "flattening", "sunlight"], "model_rms_m": [nan, 200.0, 0.1],
        "satellite": ["A"], "time_zone": ["CET"]}


def orbit_lagrange(compared=True):
    """The node goes over 360 degrees; without the numerical orbit some columns are missing."""
    import numpy as np
    n = 30
    days = np.arange(n) / 3.0
    swing = 0.1 * np.sin(20 * days)
    mean = {"a_km": [7087.0] * n, "e": 0.002 - 1e-5 * days, "inclination_deg": 98.2 - 0.002 * days,
            "node_deg": (355 + days) % 360, "perigee_deg": (2 - days) % 360}
    table = {"mjd_local": 61577 + days, "days": days, **mean}
    if compared:
        for name, values in mean.items():
            table["osculating_" + name] = (values + swing) % 360 if name.endswith("_deg") else values
            table["numerical_" + name] = values
        table.update({"axis_difference_m": swing, "shape_difference_m": np.abs(swing), "plane_difference_m": np.abs(swing)})
    return {**table, "force": ["flattening", "moon"], "force_a_m_day": [0.0, 0.0], "force_e_day": [0.0, 1e-7],
            "force_inclination_deg_day": [0.0, 1e-3], "force_node_deg_day": [1.0, -1e-3],
            "force_perigee_deg_day": [-3.0, 1e-3], "satellite": ["A"], "time_zone": ["CET"]}


def orbit_sky():
    import numpy as np
    a = np.linspace(0, 1, 30)
    return {
        "pass": [1] * 30 + [2] * 30, "azimuth_deg": np.r_[(300 + 120 * a) % 360, 90 + 90 * a],
        "elevation_deg": np.r_[10 + 200 * a * (1 - a), 10 + 40 * a * (1 - a)],
        "visible": [0] * 30 + [0] * 15 + [1] * 15, "pass_name": ["A, 1", "B, 2"], "site": ["X"]}


def sky_sun():
    """One place through a day and one place at a single time."""
    n = 24
    elevation = [-50 + 100 * math.sin(math.pi * k / n) for k in range(n)]
    return {"place": ["A"] * n + ["B"], "local": ["2027-06-21 12:00:00.000"] * (n + 1),
            "mjd_local": [61577 + k / n for k in range(n)] + [61577.5],
            "azimuth_deg": [(200 + 15 * k) % 360 for k in range(n)] + [180],
            "elevation_deg": elevation + [40],
            "seen_elevation_deg": [e if e > 0 else "nan" for e in elevation] + [40]}


def sky_days():
    """Polar night, usual days, sunset after midnight, polar day."""
    def row(rise, sunset, dawn, dusk, noon):
        return rise, sunset, dawn, dusk, noon
    rows = [row("nan", "nan", 9, 15, -2), row(10, 14, 8, 16, 1), row(4, 20, 2, 22, 30),
            row(1, 24.4, "nan", "nan", 40), row("nan", "nan", "nan", "nan", 44)]
    rise, sunset, dawn, dusk, noon = (list(c) for c in zip(*rows))
    return {"date": [f"2027-01-0{k}" for k in range(1, 6)], "mjd": [61406 + k for k in range(5)],
            "sunrise_h": rise, "sunset_h": sunset, "noon_h": [12] * 5,
            "civil_dawn_h": dawn, "civil_dusk_h": dusk, "nautical_dawn_h": ["nan"] * 5,
            "nautical_dusk_h": ["nan"] * 5, "astronomical_dawn_h": ["nan"] * 5,
            "astronomical_dusk_h": ["nan"] * 5, "length_h": [0, 4, 16, 23.4, 24],
            "noon_elevation_deg": noon, "equation_of_time_min": [-3, -3.5, -4, -4.4, -4.9],
            "season": ["spring (March equinox)"], "season_local": ["2027-01-03 21:24:41"],
            "time_zone": ["CET"]}


def sky_paths(latitude=48):
    """Two days and two hours; the azimuth goes through the north."""
    az = [(190 + 20 * k) % 360 for k in range(18)]
    up = [60 * math.cos(math.radians(a - 180)) for a in az]
    return {"kind": ["day"] * 36 + ["hour"] * 6, "line": ["21 Jun"] * 18 + ["21 Dec"] * 18
            + ["9 h"] * 3 + ["12 h"] * 3, "azimuth_deg": az * 2 + [120, 125, 130, 178, 180, 182],
            "elevation_deg": up + [e - 30 for e in up] + [20, 30, 40, 20, 40, 60],
            "latitude_deg": [latitude], "year": [2027]}


def sky_azimuth():
    """The target lies in the north, one sight is left out."""
    return {"mjd_local": [61540.30 + k / 900 for k in range(4)], "face": [1, 1, 2, 2],
            "test": ["ok", "ok", "left out", "ok"], "sigma_arcsec": [16] * 4,
            "target_deg": [0.002, 359.999, 0.05, 359.998], "azimuth_deg": [359.9995],
            "azimuth_sigma_arcsec": [7]}


def sky_position():
    return {"mjd_local": [61540.3, 61540.4, 61540.5, 61540.6], "face": [1, 2, 1, 2],
            "test": ["ok", "ok", "left out", "ok"], "sigma_arcsec": [12] * 4,
            "sun_azimuth_deg": [92, 128, 183, 245], "correction_arcsec": [5, -6, 90, 3],
            "latitude_deg": [48.7], "longitude_deg": [19.1], "sigma_north_m": [200],
            "sigma_east_m": [150], "correlation": [0.4], "site": ["Home_town"],
            "site_north_m": [100], "site_east_m": [-50]}


def program_tables() -> dict:
    """One small table of every kind: {program: [(file name, columns, plot types)]}."""
    a, b, c = wave(1), wave(2), wave(3)
    zero, one = [0] * N, [1] * N
    alternating = [i % 2 for i in range(N)]
    low, high = [v - 1 for v in a], [v + 1 for v in a]
    sats = [("G01", "G02", "G03", "E01", "E02", "E03")[i % 6] for i in range(N)]
    epochs = [60000 + (i // 6) * 30 / 86400 for i in range(N)]
    variogram = {"lag": small(8), "gamma": small(8, 0.1, 0.1), "pairs": small(8, 10),
                 "model_lag": small(20, 0, 0.4), "model_gamma": small(20, 0, 0.05),
                 "model": ["spherical"], "nugget": [0.1], "sill": [0.9], "range": [5]}
    grid = {"x": [i % 10 for i in range(100)], "y": [i // 10 for i in range(100)],
            "value": wave(1, 100), "variance": [0.5] * 100}
    pca = {"component": [1, 2], "explained": [0.7, 0.3], "channel": ["X", "Y", "Z"],
           "loading_1": [0.5, -0.5, 0.1], "loading_2": [0.1, 0.2, 0.9]}
    enu = {"mjd": MJD, "e_m": a, "n_m": b, "u_m": c}
    sigma = {"sigma_e_m": one, "sigma_n_m": one, "sigma_u_m": one}
    return {
        "filter": [("filter_T_c.csv", {"time_mjd": MJD, "original": a, "filtered": b,
                                       "residual": c}, ["overview", "diagnostics"])],
        "regression": [
            ("T_c_regression.csv", {"mjd": MJD, "original": a, "fitted": b, "residual": c},
             ["overview", "diagnostics"]),
            ("T_c_prediction.csv", {"mjd": [60000 + i for i in range(N)], "predicted": a,
                                    "conf_low": low, "conf_high": high, "pred_low": low,
                                    "pred_high": high}, ["prediction"]),
            ("T_c_regression_influence.csv",
             {"mjd": MJD, "leverage": high, "std_residual": a, "cooks_distance": high,
              "leverage_threshold": [1.5], "cooks_threshold": [1.5]}, ["influence"])],
        "stationarity": [("T_c_stationarity.csv",
                          {"mjd": MJD, "original": a, "residual": b, "diff1": c, "diff2": c},
                          ["overview", "correlogram", "diagnostics"])],
        "arima": [("T_c_arima.csv",
                   {"mjd": MJD + ["nan"] * 5, "original": a + ["nan"] * 5,
                    "residual": ["nan"] * 2 + b[2:] + ["nan"] * 5,
                    "fitted": ["nan"] * 2 + c[2:] + ["nan"] * 5,
                    "forecast": ["nan"] * N + [0] * 5, "lower95": ["nan"] * N + [-1] * 5,
                    "upper95": ["nan"] * N + [1] * 5},
                   ["overview", "forecast", "correlogram", "diagnostics"])],
        "ssa": [
            ("T_c_ssa.csv", {"mjd": MJD, "original": a, "trend": b, "noise": c,
                             "signal": ["nan"] * N}, ["overview", "diagnostics"]),
            ("T_c_ssa_components.csv",
             {"mjd": MJD, "F1": a, "F2": b, "F3": c, "component": [1, 2, 3],
              "eigenvalue": [3, 2, 1], "variance": [0.6, 0.3, 0.1],
              "group": ["signal", "signal", "noise"], "w1": [1, 0.5, 0], "w2": [0.5, 1, 0],
              "w3": [0, 0, 1], "window": [30]}, ["components", "variance", "wcorr"])],
        "decomposition": [("decomposition_T_c.csv",
                           {"time_mjd": MJD, "original": a, "trend": b, "seasonal": c,
                            "residual": c}, ["components", "diagnostics"])],
        "spectral": [
            ("spectral_T_c_spectrum.csv",
             {"frequency_cpd": small(N, 0, 0.01), "power": high, "amplitude": high,
              "peak_period_days": [10, 5], "method": ["fft"], "n_obs": [N],
              "span_days": [100]}, ["spectrum"]),
            ("spectral_T_c_spectrogram.csv",
             {"mjd": [50000 + i // 30 for i in range(N)],
              "frequency_cpd": [(i % 30) * 0.02 for i in range(N)], "power": high},
             ["spectrogram"])],
        "kalman": [("kalman_T_c_filter.csv",
                    {"mjd": MJD, "measured": a, "filtered": b, "filtered_std": one,
                     "innovation": c, "innovation_std": one, "gain": one,
                     "forecast_mjd": [50080, 50081], "forecast": [0, 0],
                     "forecast_std": [1, 2], "model": ["local_level"], "q": [1], "r": [1]},
                    ["overview", "forecast", "innovations", "diagnostics"])],
        "qc": [("qc_T_c_flags.csv",
                {"mjd ": MJD, " utc ": ["x"] * N, " value ": a,
                 " flag": [1 if 20 <= i < 30 else 6 if i == 50 else 0 for i in range(N)]},
                ["overview", "coverage", "distribution"])],
        "clustering": [("clustering_T_c_features.csv",
                        {"mjd": MJD, "value": a, "label": [-1] + alternating[1:],
                         "z_value": a, "z_slope": b, "cluster": [0, 1], "name": ["on", "off"],
                         "method": ["dbscan"]}, ["overview", "features", "silhouette"])],
        "simulate": [
            ("simulate_T_c_envelope.csv", {"t": small(N), "p05": low, "p25": low, "p50": a,
                                           "p75": high, "p95": high, "original": b},
             ["envelope"]),
            ("simulate_T_c_summary.csv",
             {"sim_1": a, "sim_2": b, "sim_mean": c, "sim_std": high, "acf_sim": wave(1, 20),
              "parameter": ["mean", "ar[1]"], "estimate": [1, 2], "lower_ci": [0, 2],
              "upper_ci": [2, 2], "model": ["arima"]}, ["replicas", "statistics",
                                                        "parameters"])],
        "evt": [
            ("evt_T_c_pot.csv",
             {"value": small(50, 0.1, 0.1), "xi": [0.1], "sigma": [1], "threshold": [3],
              "candidate": [2, 3, 4], "mean_excess": [1, 1, 1], "candidate_sigma": [1, 1, 1],
              "candidate_xi": [0.1, 0, 0], "return_period": [10, 100, 1000],
              "estimate": [4, 5, 6], "lower_ci": [3, 4, 5], "upper_ci": [5, 6, 8],
              "time_unit": ["days"]}, ["pot_threshold", "pot_fit", "pot_return_levels"]),
            ("evt_T_c_block_maxima.csv",
             {"value": small(30), "xi": [0], "sigma": [5], "mu": [12],
              "return_period": [10, 100], "estimate": [4, 5], "lower_ci": [4, 5],
              "upper_ci": [4, 5], "time_unit": ["days"]},
             ["block_maxima_fit", "block_maxima_return_levels"])],
        "kriging": [
            ("T_c_kriging_predictions.csv", {"mjd": MJD, "value": a, "ci_lower": low,
                                             "ci_upper": high, "is_observed": alternating},
             ["predictions"]),
            ("T_c_kriging_variogram.csv", variogram, ["variogram"]),
            ("T_c_kriging_crossval.csv", {"mjd": MJD, "error": a, "std_error": b},
             ["crossval"])],
        "spline": [
            ("T_c_spline_fit.csv", {"index": small(N, 0), "mjd": MJD, "observed": a,
                                    "fitted": b, "residual": c, "ci_lower": low,
                                    "ci_upper": high}, ["overview", "diagnostics"]),
            ("T_c_spline_cv.csv", {"n_ctrl": [5, 6, 7], "cv_rmse": [3, 2, 2],
                                   "knot_index": [50, 100], "n_ctrl_used": [6],
                                   "r_squared": [0.9]}, ["crossval"])],
        "spatial": [
            ("spatial_T_c_points.csv", {"x": [1, 5, 8], "y": [2, 3, 9], "value": [0, 1, 0]},
             None),
            ("spatial_T_c_grid.csv", grid, ["map", "uncertainty"]),
            ("spatial_T_c_variogram.csv", variogram, ["variogram"]),
            ("spatial_T_c_cv.csv", {"x": [1, 5, 8], "y": [2, 3, 9], "error": [-1, 0.1, 1]},
             ["crossval"])],
        "multivariate": [
            ("multivariate_T_channels.csv", {"mjd": MJD, "X": a, "Y": b, "Z": c},
             ["channels", "correlation"]),
            ("multivariate_T_ccf.csv",
             {"lag": small(21, -10), "ccf_1": wave(1, 21), "ccf_2": wave(2, 21),
              "channel_a": ["X", "X"], "channel_b": ["Y", "Z"], "threshold": [0.1]}, ["ccf"]),
            ("multivariate_T_pca.csv", {"mjd": MJD, "score_1": a, "score_2": b, **pca},
             ["pca", "pca_scores"]),
            ("multivariate_T_mssa.csv", {"mjd": MJD, "rc_1": a, "rc_2": b,
                                         "explained": [0.8, 0.2], "window": [20]}, ["mssa"]),
            ("multivariate_T_var.csv",
             {"mjd": MJD, "residual_1": a, "residual_2": b, "channel": ["X", "Y"],
              "order": [1], "coef_lag": [1] * 4, "coef_to": [1, 1, 2, 2],
              "coef_from": [1, 2, 1, 2], "coef": [0.5, 0, 0, 0.5], "granger_from": [1, 2],
              "granger_to": [2, 1], "granger_f": [9, 1], "granger_p": [0, 0.5],
              "granger_significant": [1, 0]}, ["var", "var_residuals"]),
            ("multivariate_T_factor.csv",
             {"mjd": MJD, "score_1": a, "score_2": b, **pca, "communality": [0.9, 0.8, 0.1],
              "rotation": ["varimax"]}, ["factor", "factor_scores"]),
            ("multivariate_T_cca.csv", {"mjd": MJD, "x_1": a, "y_1": b, "pair": [1],
                                        "correlation": [0.4]}, ["cca"]),
            ("multivariate_T_lda.csv", {"ld_1": a, "ld_2": b, "true_label": alternating,
                                        "predicted_label": zero, "accuracy": [0.5],
                                        "method": ["LDA"]}, ["lda"]),
            ("multivariate_T_mahalanobis.csv",
             {"mjd": MJD, "distance2": [1e6] + high[1:], "outlier": [1] + zero[1:],
              "threshold": [9], "n_channels": [3]}, ["mahalanobis"]),
            ("multivariate_T_manova.csv",
             {"root": [1], "eigenvalue": [2], "channel": ["X", "Y"], "mean_1": [1, -1],
              "mean_2": [0, 1], "wilks_lambda": [0.5], "wilks_p": [0.01]}, ["manova"])],
        "geodesy": [
            ("geodesy_T_distances.csv", {"pair": [1, 2], "distance_m": [90000, 0],
                                         "azimuth_fwd_deg": [359, 0], "method": ["karney"],
                                         "sigma_distance_m": [0.02, math.nan],
                                         "sigma_azimuth_fwd_arcsec": [0.1, math.nan]},
             ["distances", "accuracy"]),
            ("geodesy_T_direct.csv",
             {"point": [1, 2], "start_lat_deg": [48, 0], "start_lon_deg": [17, 179.9],
              "end_lat_deg": [48.1, 0.1], "end_lon_deg": [17.1, -179.9],
              "distance_m": [13000, 24000], "ellipse_a_m": [0.05, 0.1],
              "ellipse_b_m": [0.01, 0.02], "ellipse_azimuth_deg": [30, 170],
              "confidence": [0.95], "method": ["karney"]}, ["end_points"]),
            ("geodesy_T_line_points.csv",
             {"pair": [1, 1, 1, 2, 2], "geodesic_lat_deg": [10, 11, 10, 10, 0],
              "geodesic_lon_deg": [170, -180, -170, -170, 0],
              "loxodrome_lat_deg": [10, 10, 10, 10, 0],
              "loxodrome_lon_deg": [170, 180, -170, -170, 0], "method": ["karney"]},
             ["line_map"]),
            ("geodesy_T_lines.csv", {"pair": [1, 2], "geodesic_m": [2e6, 0],
                                     "loxodrome_m": [2.1e6, 0], "method": ["karney"]},
             ["line_lengths"]),
            ("geodesy_T_polygon.csv",
             {"vertex": [1, 2, 3], "lat_deg": [48, 48, 48.1], "lon_deg": [17, 17.1, 17],
              "area_m2": [4e7], "sigma_area_m2": [30], "perimeter_m": [3e4],
              "plane": ["UTM 33N"], "plane_area_m2": [3.9e7], "method": ["karney"]},
             ["polygon"])],
        "transform": [
            ("transform_T_points.csv",
             {"point": [1, 2], "out_1": [48, 49], "out_2": [17, 18], "out_3": [200, 300],
              "sigma_m_1": [1, 2], "sigma_m_2": [1, 2], "sigma_m_3": [1, 2],
              "ellipse_a_m": [3, 5], "ellipse_b_m": [2, 4], "ellipse_azimuth_deg": [10, 120],
              "confidence": [0.95], "input_system": ["ECEF"], "output_system": ["GEOD"]},
             ["points", "accuracy"]),
            ("transform_T_covariance.csv",
             {"point": one[:6] + [3] * (N - 6), "sample_m_1": a, "sample_m_2": b, "sample_m_3": c,
              "cov_point": [1] * 9 + [3] * 9, "cov_row": [1, 1, 1, 2, 2, 2, 3, 3, 3] * 2,
              "cov_col": [1, 2, 3] * 6, "cov_m2": [1, 0, 0, 0, 1, 0, 0, 0, 0] * 2,
              "confidence": [0.95], "input_system": ["ECEF"], "output_system": ["ENU"]},
             ["covariance_1", "covariance_3"])],
        "helmert": [
            ("helmert_T_points.csv",
             {"point": ["A", "B", "C", "D"],
              "role": ["identical", "left_out", "identical", "transformed"],
              "x_m": [0, 10, 5, 3], "y_m": [0, 1, 9, 3],
              **{f"{s}residual_{k}_m": [0.01, -0.02, 0.01, "nan"]
                 for s in ("", "sigma_") for k in "xyz"}}, ["residual_map", "residuals"]),
            ("helmert_T_parameters.csv",
             {"parameter": ["TX", "RZ", "scale"], "value": [1, 2, 0], "sigma": [0.1, 0.2, 0],
              "unit": ["m", "arcsec", "ppm"], "correlation_TX": [1, 0.5, "nan"],
              "correlation_RZ": [0.5, 1, "nan"]}, ["correlation"])],
        "network": [
            ("network_T_points.csv",
             {"point": ["A", "B", "C"], "role": ["fixed", "weighted", "new"],
              "x_m": [0, 10, 5], "y_m": [0, 1, 9], "height_m": [100, 101, 102],
              "sigma_m": [0, 0.001, 0.002], "axes": ["en"]}, ["network_map", "height_accuracy"]),
            ("network_T_observations.csv",
             {"from": ["A", "B", "C"], "to": ["B", "C", "A"], "sigma_m": [0.001] * 3,
              "correction_m": [0.001, -0.002, 0.05], "sigma_correction_m": [0.001] * 3,
              "test": ["ok", "SUSPICIOUS", "left out"]}, ["corrections"]),
            ("network_T_closures.csv",
             {"type": ["loop", "line"], "route": ["A - B - C - A", "A - B"],
              "closure_m": [0.05, -0.001], "limit_m": [0.004, 0.003]}, ["closures"]),
            ("network_T_covariance.csv",
             {"point_1": ["B", "B", "C"], "point_2": ["B", "C", "C"],
              "covariance_m2": [1e-6, 1e-6, 4e-6], "correlation": [1, 0.5, 1]}, ["correlation"]),
            ("network_T_positions.csv", plan_points(), ["plan"]),
            ("network_T_measurements.csv", plan_measurements(), ["residuals", "reliability"])],
        "deformation": [
            ("deformation_T_points.csv", epoch_points(), ["movements", "movement_test"]),
            ("deformation_T_strain.csv", epoch_strain(), ["strain"]),
            ("deformation_T_map.csv", load_map(), ["subsidence", "horizontal"]),
            ("deformation_T_outline.csv", {"load": ["lake"] * 3, "x_m": [2, 3, 2], "y_m": [2, 2, 4]},
             None),
            ("deformation_T_distance.csv",
             {"distance_m": [1, 100, 1000, 1e6], "up_m_per_kg": [-1e-10, -1e-12, -1e-13, -1e-17],
              "away_m_per_kg": [-1e-11, -1e-13, -1e-14, -1e-18]}, ["distance"]),
            ("deformation_T_stations.csv", plate_stations(), ["plate_velocities", "plate_differences"]),
            ("deformation_T_poles.csv",
             {"plate": ["P", "Q", "Q"], "relative_to": ["frame", "frame", "P"], "latitude_deg": [55, -62, 10],
              "longitude_deg": [-99, 110, 20], "rate_deg_myr": [0.25, 0.67, 0.9], "ellipse_a_deg": [2, 1, 1],
              "ellipse_b_deg": [1, 1, 1], "ellipse_azimuth_deg": [30, 0, 0], "confidence": [0.95]},
             ["plate_poles"]),
            ("deformation_T_tide.csv", tide_series(), ["tide_movement", "tide_causes", "tide_up", "tide_path"]),
            ("deformation_T_globe.csv",
             {"latitude_deg": [-90, -90, -90, 0, 0, 0, 90, 90, 90], "longitude_deg": [-180, 0, 180] * 3,
              "up_mm": [-90, -90, -90, 40, 300, 40, -90, -90, -90], "time": ["2027-01-20 23:30:00 UTC"],
              "highest_point": ["A"], "moon_latitude_deg": [20], "moon_longitude_deg": [170],
              "sun_latitude_deg": [-20], "sun_longitude_deg": [-30]}, ["tide_globe"]),
            ("deformation_T_ground.csv", mine_map(),
             ["mine_subsidence", "mine_strain", "mine_development"]),
            ("deformation_T_history.csv",
             {"point": [f"P{k}" for k in range(8) for _ in range(3)], "year": [2024, 2025, 2026] * 8,
              "subsidence_m": [k * i / 10 for k in range(8) for i in range(3)],
              "tilt_x_mm_m": [1] * 24, "tilt_y_mm_m": [0] * 24}, ["mine_history"])],
        "sky": [
            ("sky_T_times.csv", {"utc": ["2027-01-01 00:00:00"]}, None),
            ("sky_T_ut1.csv", {"mjd": [60000, 60010, 60020], "ut1_minus_utc_s": [0.1, 0.2, 0.15],
                               "time_mjd": [60010, 61800], "time_ut1_minus_utc_s": [0.2, 0.15],
                               "time_known": [1, 0]}, ["ut1"]),
            ("sky_T_sun.csv", sky_sun(), ["sun_position"]),
            ("sky_T_days.csv", sky_days(), ["daylight", "day_length"]),
            ("sky_T_paths.csv", sky_paths(), ["sun_paths"]),
            ("sky_T_azimuth.csv", sky_azimuth(), ["target"]),
            ("sky_T_position.csv", sky_position(), ["position", "sights"])],
        "orbit": [
            ("orbit_T_elements.csv", {"name": ["A"]}, None),
            ("orbit_T_track.csv", orbit_track(), ["ground_track", "elements", "forces"]),
            ("orbit_T_passes.csv", orbit_passes(), ["pass_times"]),
            ("orbit_T_sky.csv", orbit_sky(), ["sky_tracks"]),
            ("orbit_T_fit.csv", orbit_fit(), ["fit_models", "fit_residuals"]),
            ("orbit_T_lagrange.csv", orbit_lagrange(), ["mean_elements", "force_rates"])],
        "gnss_qc": [
            ("gnss_qc_T_epochs.csv", {"mjd_gps": MJD, "gps": one, "galileo": one, "clock_ms": a,
                                      "jump_mjd_gps": MJD[3:4], "jump_ms": [1], "jump_code_only": [0]},
             ["satellites"]),
            ("gnss_qc_T_tracking.csv", gnss_qc_tracking(), ["tracking_gps", "tracking_galileo"]),
            ("gnss_qc_T_signals.csv", gnss_qc_signals(), ["signals", "signals_elevation"]),
            ("gnss_qc_T_directions.csv", {
                "signal": ["G1C", "G1C", "G2W", "E1C"], "elevation_deg": [2.5, 87.5, 42.5, 42.5],
                "azimuth_deg": [5, 355, 185, 185], "multipath_m": [0.5, "nan", 0.3, 0.2],
                "strength_dbhz": [30, 50, "nan", 45]}, ["sky"]),
            ("gnss_qc_T_orbits.csv", gnss_qc_products(
                ("up_m", "along_m", "across_m"),
                {"positions_percent": [100, 90], "rms_up_m": [0.3, 20], "rms_along_m": [0.3, 40],
                 "rms_across_m": [0.2, 1], "sunlight_m2_kg": [0.02, 0.01], "wrong_satellite": ["G01"],
                 "wrong_mjd_gps": [60384], "wrong_m": [0.4]}), ["orbits", "orbits_gps", "orbits_galileo"]),
            ("gnss_qc_T_elements.csv", gnss_qc_elements(),
             ["constellation", "elements_gps", "elements_galileo"]),
            ("gnss_qc_T_clocks.csv", gnss_qc_products(
                ("point_ns",),
                {"values_percent": [100, 90], "offset_us": [100, -5], "drift_ns_day": [3, 0.1],
                 "noise_ns": [0.01, 0.002], "jump_satellite": ["E02", "all"], "jump_mjd_gps": [60384.1, 60384.2],
                 "jump_ns": [5, 100], "jump_single": [1, 0], "gap_satellite": ["G01"],
                 "gap_start_mjd_gps": [60384.3], "gap_end_mjd_gps": [60384.4]}),
             ["clocks", "clocks_gps", "clocks_galileo"]),
            # No clock of E02 is known.
            ("gnss_qc_T_navigation.csv", gnss_qc_products(
                ("up_m", "along_m", "across_m", "clock_m", "distance_m"),
                {"rms_up_m": [0.3, 0.2], "rms_along_m": [0.3, 0.4], "rms_across_m": [0.2, 1], "rms_clock_m": [0.4, "nan"],
                 "rms_distance_m": [0.3, "nan"], "no_message_percent": [0, 20], "unhealthy_percent": [0, 0],
                 "antennas": [1]}, unknown=("clock_m", "distance_m")),
             ["navigation", "navigation_gps", "navigation_galileo"])],
        "iono": [
            ("iono_T_vertical.csv", {"mjd_gps": MJD, "vtec_tecu": a, "sigma_tecu": one, "north_tecu_deg": a,
                                     "east_tecu_deg": a, "map_tecu": a}, ["vtec"]),
            ("iono_T_signals.csv", iono_signals(), ["signals", "pierce_points", "roti"]),
            ("iono_T_grid.csv", {
                "mjd_gps": [60384.0] * 6 + [60384.25] * 6, "lat_deg": [48, 48, 48, 49, 49, 49] * 2,
                "lon_deg": [14, 15, 16] * 4, "vtec_tecu": ["nan"] + [20 + i for i in range(11)],
                "sigma_tecu": ["nan"] + [0.5 + i / 10 for i in range(11)], "global_tecu": [21 + i % 3 for i in range(12)]},
             ["tec_map", "tec_sigma", "global_maps"]),
            ("iono_T_points.csv", {
                "mjd_gps": [60384.0] * 3 + [60384.25] * 3, "station": ["AAAA", "BBBB", "BBBB"] * 2, "satellite": ["G01"] * 6,
                "lat_deg": [48] * 6, "lon_deg": [15] * 6, "vtec_tecu": [20, 21, 50, 30, 31, 32], "used": [1, 1, 0, 1, 1, 1],
                "without_station_tecu": [20.5, 20, 21, "nan", 32, 33], "back_tecu": [20] * 6, "global_tecu": [21] * 6,
                "name": ["AAAA", "BBBB"], "name_lat_deg": [48, 50], "name_lon_deg": [15, 16]},
             ["map_errors", "map_stations"]),
            ("iono_T_check.csv", {
                "method": ["IDW, power 2.0", "global maps"], "count": [5, 5], "mean_tecu": [0, 1], "rms_tecu": [1.5, 1.2],
                "median_tecu": [0.8, 0.7]}, ["methods"])],
        "tropo": [
            ("tropo_T_epochs.csv", {
                "mjd_gps": MJD, "ztd_mm": [2250 + v for v in a], "sigma_ztd_mm": one, "gradient_n_mm": a,
                "gradient_e_mm": b, "sigma_gradient_n_mm": one, "sigma_gradient_e_mm": one, "satellites": one,
                "EUR_mjd_gps": MJD[::4], "EUR_ztd_mm": [2250] * len(MJD[::4]),
                "EUR_gradient_n_mm": ["nan"] * len(MJD[::4]), "EUR_gradient_e_mm": ["nan"] * len(MJD[::4])},
             ["zenith", "gradients"]),
            ("tropo_T_intervals.csv", {
                "mjd_gps": MJD, "ztd_mm": [2250 + v for v in a], "pressure_hpa": [950 + v for v in b],
                "zwd_mm": [100 + v for v in a], "iwv_kg_m2": [15 + v for v in a], "interval_min": [60],
                "EUR_mjd_gps": MJD[:5], "EUR_difference_ztd_mm": a[:5], "EUR_difference_iwv_kg_m2": b[:5]},
             ["water", "comparison"]),
            ("tropo_T_weather.csv", {
                "mjd_gps": MJD[:5], "ztd_mm": [2250 + v for v in a[:5]], "gnss_ztd_mm": [2251, "nan", 2249, 2250, 2252],
                "zwd_mm": [100 + v for v in a[:5]], "zwd_dousa_elias_mm": [98 + v for v in a[:5]],
                "iwv_kg_m2": [15 + v for v in a[:5]], "gnss_iwv_kg_m2": [15, "nan", 15, 16, 15],
                "lambda": [3 + v for v in a[:5]], "gamma": [3.3 + v for v in a[:5]]},
             ["weather_model", "decay"]),
            ("tropo_T_map.csv", {
                "mjd_gps": [60384.0] * 6 + [60384.25] * 6, "lat_deg": [49, 49, 49, 48, 48, 48] * 2,
                "lon_deg": [14, 15, 16] * 4, "ztd_mm": [2300 + i for i in range(12)], "zwd_mm": [100 + i for i in range(12)],
                "model_zwd_mm": [101 + i % 3 for i in range(12)], "iwv_kg_m2": [15 + i for i in range(12)]},
             ["ztd_map", "zwd_map", "iwv_map", "gnss_effect"]),
            ("tropo_T_stations.csv", {
                "station": ["AAAA", "BBBB", "CCCC"], "lat_deg": [48.2, 48.6, 48.9], "lon_deg": [14.2, 15.1, 15.8],
                "used": [1, 1, 0], "mean_mm": [1, -2, 30], "std_mm": [3, 4, 5], "model_mean_mm": [3, -5, 35],
                "model_std_mm": [4, 4, 4], "variant": ["C"]}, ["stations"]),
            ("tropo_T_times.csv", {
                "mjd_gps": MJD[:5], "mean_mm": a[:5], "std_mm": [5, 6, 5, 4, 5], "model_mean_mm": b[:5],
                "model_std_mm": [7, 8, 7, 6, 7], "variant": ["C"]}, ["errors"]),
            ("tropo_T_check.csv", {
                "left_out": ["one place"] * 2 + ["a half"] * 2, "variant": ["A", "E"] * 2,
                "description": ["wet delay only from GNSS", "only the weather model"] * 2, "mean_mm": [1, 2, 1, 2],
                "std_mm": [5, 7, 6, 7], "rms_mm": [5.1, 7.3, 6.1, 7.3]}, ["variants"]),
            ("tropo_T_points.csv", {
                "name": ["LOW"] * 5 + ["HIGH"] * 5, "height_m": [200] * 5 + [1500] * 5, "mjd_gps": MJD[:5] * 2,
                "ztd_mm": [2300 + v for v in a[:5]] + [1900 + v for v in b[:5]],
                "iwv_kg_m2": [15, 16, 15, 14, 15, 7, 7, 8, 7, 7]}, ["points"])],
        "gnss": [
            ("gnss_T_satcount.csv", {"mjd": MJD, "gps": one, "glonass": zero, "galileo": one,
                                     "beidou": zero}, ["satcount"]),
            ("gnss_T_sky.csv", {"mjd": epochs, "satellite": sats,
                                "elevation_deg": [30 + i / 10 for i in range(N)],
                                "azimuth_deg": small(N)}, ["skyplot", "elevation"]),
            ("gnss_T_spp_epochs.csv", {"mjd": MJD, "clk_us": a, "pdop": high, "n_sats": one},
             ["spp_solution"]),
            ("gnss_T_ppp_epochs.csv", {"mjd": MJD, "clk_us": a, "ztd_total_m": high,
                                       "n_sats": one}, ["ppp_solution"]),
            ("gnss_T_spp_errors.csv", {**enu, "relative_to": ["mean position"]},
             ["spp_position", "spp_scatter"]),
            ("gnss_T_ppp_errors.csv", {**enu, **sigma, "converged": zero[:9] + one[9:],
                                       "relative_to": ["EPN"]},
             ["ppp_position", "ppp_scatter"]),
            ("gnss_T_spp_satellites.csv", {"mjd": epochs, "satellite": sats, "code_m": a},
             ["spp_residuals"]),
            ("gnss_T_ppp_satellites.csv", {"mjd": epochs, "satellite": sats, "code_m": a,
                                           "phase_m": ["nan"] * 6 + b[6:]},
             ["ppp_residuals", "ppp_satellites"]),
            ("gnss_T_spp_isb.csv", {"mjd": MJD, "GALILEO": a}, ["spp_isb"]),
            ("gnss_T_ppp_trajectory.csv", {**enu, **sigma, "speed_kmh": high, "n_sats": one},
             ["trajectory", "motion"])],
    }


def iono_signals(roti=0.1, maps=20.0) -> dict:
    return {"satellite": ["G01"] * 3 + ["E02"] * 3, "part": [1, 1, 1, 2, 2, 2],
            "mjd_gps": [60384.1, 60384.2, 60384.3] * 2, "elevation_deg": [20, 60, 30] * 2,
            "azimuth_deg": [10, 60, 200] * 2, "pierce_lat_deg": [45, 50, 52, 51, 49, 44],
            "pierce_lon_deg": [179, -179, -178, 175, 178, 179], "stec_tecu": [40, 25, 35] * 2,
            "vtec_tecu": [20, 22, 21, 19, 22, 24], "map_tecu": [maps] * 6, "roti_tecu_min": [roti] * 6,
            "station_lat_deg": [49], "station_lon_deg": [179], "roti_limit": [0.5]}


def gnss_qc_tracking(elevations=True) -> dict:
    """G01 with a gap and a slip, G02 never recorded, E01 without an ephemeris."""
    day = 60384
    visible = {"visible_satellite": ["G01", "G02"], "visible_start_mjd_gps": [day, day + 0.2],
               "visible_end_mjd_gps": [day + 0.4, day + 0.5]}
    return {"satellite": ["G01", "G01", "E01"], "start_mjd_gps": [day, day + 0.2, day],
            "end_mjd_gps": [day + 0.18, day + 0.4, day + 0.3],
            **(visible if elevations else dict.fromkeys(visible, ())),
            "interruption_satellite": ["G01", "G01", "G01", "E01"],
            "interruption_mjd_gps": [day + 0.2, day + 0.3, day + 0.39, day + 0.1],
            "interruption_kind": ["gap", "slip", "reported", "slip"],
            "interruption_length_s": [1728, 0, 0, 0],
            "interruption_elevation_deg": [40, 50, 5, "nan"] if elevations else ["nan"] * 4,
            "gap_start_mjd_gps": [day + 0.45], "gap_end_mjd_gps": [day + 0.47], "mask_deg": [10]}


def gnss_qc_signals() -> dict:
    return {"signal": ["G1C", "G2W", "E1C"], "codes_percent": [100, 99, "nan"],
            "phases_percent": [100, 99, "nan"], "codes": [10, 9, 0], "multipath_m": [0.3, 0.4, "nan"],
            "strength_dbhz": [45, 35, "nan"], "ring_signal": ["G1C", "G1C", "G2W", "E1C"],
            "ring_elevation_deg": [12.5, 17.5, 12.5, 12.5], "ring_multipath_m": [0.5, 0.4, 0.6, "nan"],
            "ring_strength_dbhz": [35, 38, 20, 36]}


def gnss_qc_products(points, rest, unknown=()) -> dict:
    """G01 and E02 with one value in an hour; the columns unknown are missing for E02."""
    n = 24
    return {"satellite": ["G01", "E02"], "point_satellite": ["G01"] * n + ["E02"] * n,
            "point_mjd_gps": [60384 + i / 24 for i in range(n)] * 2,
            **{c: [math.sin(i / 3) for i in range(n)] + (["nan"] * n if c in unknown else [0.1] * n) for c in points},
            **rest}


def gnss_qc_elements() -> dict:
    n = 24
    turn = [(40 + 30 * i) % 360 for i in range(n)]
    return {"satellite": ["G01"] * n + ["E02"] * n, "mjd_gps": [60384 + i / 24 for i in range(n)] * 2,
            "semi_major_axis_km": [26560 + math.sin(i) for i in range(n)] + [29600] * n,
            "eccentricity": [0.01] * n + [0.0002] * n, "inclination_deg": [55] * n + [56] * n,
            "node_deg": [40 - i / 500 for i in range(n)] + [160] * n,
            "perigee_deg": [359.9 + i / 100 for i in range(n)] + [20] * n, "argument_of_latitude_deg": turn * 2}


def tide_series(points=("A", "B"), days=5, ocean=True) -> dict:
    """Simple waves of half a day at several points, one value in an hour."""
    n = 24 * days + 1
    wave = [100 * math.cos(2 * math.pi * i / 12.42) for i in range(n)] * len(points)
    table = {"point": [p for p in points for _ in range(n)],
             "time": [f"2027-01-{15 + i // 24:02d} {i % 24:02d}:00:00" for i in range(n)] * len(points),
             "mjd_utc": [61420 + i / 24 for i in range(n)] * len(points)}
    for part, share in (("", 1), ("moon_", 0.6), ("sun_", 0.3), ("correction_", 0.02), ("ocean_", 0.08)):
        if ocean or part != "ocean_":
            for axis, size in (("up", 1), ("north", 0.3), ("east", 0.4)):
                table[f"{part}{axis}_mm"] = [v * share * size for v in wave]
    return {**table, "time_zone": ["UTC"], "permanent": ["include"]}


def plate_stations():
    """Four stations on both sides of the 180 degrees meridian and a place without a velocity."""
    nan = float("nan")
    return {"station": ["S1", "S2", "S3", "S4", "own"], "plate": ["P"] * 5,
            "result": ["moves with the plate"] * 2 + ["MOVES DIFFERENTLY", "left out by you", "computed"],
            "latitude_deg": [-10, 5, 0, 12, 3], "longitude_deg": [170, 175, -178, -170, 179],
            "velocity_e_mm": [-60, -61, -10, -60, nan], "velocity_n_mm": [30, 31, 30, 30, nan],
            "model_e_mm": [-60.2] * 5, "model_n_mm": [30.1] * 5,
            "difference_e_mm": [0.2, -0.8, 50.2, 0.2, nan], "difference_n_mm": [-0.1, 0.9, -0.1, -0.1, nan],
            "ellipse_a_mm": [0.5] * 4 + [nan], "ellipse_b_mm": [0.3] * 4 + [nan],
            "ellipse_azimuth_deg": [20] * 4 + [nan], "confidence": [0.95]}


def plan_points() -> dict:
    return {"point": ["A", "B", "C"], "role": ["fixed", "weighted", "new"],
            "x_m": [480000, 480900, 480400], "y_m": [1230000, 1230100, 1230800],
            "ellipse_a_m": ["nan", 0.004, 0.009], "ellipse_b_m": ["nan", 0.003, 0.005],
            "ellipse_azimuth_deg": ["nan", 20, 110], "confidence": [0.95], "axes": ["yx"],
            "datum": ["known"]}


def plan_measurements() -> dict:
    nan = "nan"
    return {"type": ["distance", "angle", "direction", "vector"], "station": ["A", "C", "A", "B"],
            "target": ["C", "A", "C", "C"], "second_target": ["-", "B", "-", "-"],
            "correction": [-60, 0.5, 4, 1], "sigma_correction": [3, 1, 1, 2],
            "correction_2": [nan, nan, nan, -2], "sigma_correction_2": [nan, nan, nan, 2],
            "redundancy": [nan, 0.2, 0.6, 0.7], "influence_m": [nan, 0.004, 0.002, 0.005],
            "test": ["left out", "ok", "SUSPICIOUS", "ok"], "power": [0.8]}


def spatial_points() -> dict:
    return {**plan_points(), "sigma_east_m": [0, 0.002, 0.003], "sigma_north_m": [0, 0.002, 0.003],
            "sigma_up_m": [0, 0.004, 0.009], "axes": ["en"], "origin": ["middle"]}


def epoch_points() -> dict:
    nan = "nan"
    return {"point": ["A", "B", "C", "D"], "result": ["fixed", "stable", "not significant", "MOVED"],
            "x_m": [0, 900, 800, 100], "y_m": [0, 50, 900, 850],
            "movement_x_m": [0, 0.001, 0.003, 0.03], "movement_y_m": [0, 0, -0.002, 0.02],
            "ellipse_a_m": [nan, 0.004, 0.005, 0.005], "ellipse_b_m": [nan, 0.003, 0.004, 0.004],
            "ellipse_azimuth_deg": [nan, 20, 110, 40], "detectable_m": [nan, 0.007, 0.008, 0.008],
            "confidence": [0.95], "power": [0.8], "axes": ["yx"], "datum": ["given"]}


def load_map(axes="en"):
    """Map 6 x 5 nodes, everything moves to the point (2, 2)."""
    x, y = [i % 6 for i in range(30)], [i // 6 for i in range(30)]
    return {"x_m": x, "y_m": y, "up_m": [-0.01 / (1 + (a - 2) ** 2 + (b - 2) ** 2) for a, b in zip(x, y)],
            "movement_x_m": [0.001 * (2 - a) for a in x], "movement_y_m": [0.001 * (2 - b) for b in y],
            "axes": [axes], "mass_kg": [2e9]}


def mine_map():
    """The map of load_map() at one date and in the final state, where everything is doubled."""
    t = load_map()
    half = {"x_m": t["x_m"], "y_m": t["y_m"], "subsidence_m": [-v for v in t["up_m"]],
            "movement_x_m": t["movement_x_m"], "movement_y_m": t["movement_y_m"],
            "strain_largest_mm_m": small(30), "strain_smallest_mm_m": [-v for v in small(30)]}
    out = {k: v + (v if k in ("x_m", "y_m") else [2 * i for i in v]) for k, v in half.items()}
    return {"date": ["2025-01-01"] * 30 + ["final"] * 30, **out, "axes": ["en"]}


def epoch_strain() -> dict:
    return {"region": ["area", "triangle", "triangle"], "point_1": ["-", "A", "A"],
            "point_2": ["-", "B", "C"], "point_3": ["-", "C", "D"], "x_m": [450, 566, 300],
            "y_m": [450, 316, 583], "largest_ppm": [10, 2, 40], "smallest_ppm": [-5, 1, -20],
            "azimuth_deg": [30, 10, 50], "dilatation_ppm": [5, 3, 20], "p_value": [0.001, 0.4, 0],
            "significance": [0.01]}


def write_table(path: str, columns: dict) -> None:
    """Semicolon table; cells missing at the end of a shorter column stay empty."""
    n = max(len(v) for v in columns.values())
    rows = [";".join(columns)]
    rows += [";".join(str(v[i]) if i < len(v) else "" for v in columns.values())
             for i in range(n)]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(rows) + "\n")


@unittest.skipIf(plots.missing_packages(), "matplotlib is not installed")
class AllProgramsTest(unittest.TestCase):
    def test_every_table_of_every_program(self):
        tables = program_tables()
        self.assertEqual(set(tables) | {"homogeneity", "outlier"}, set(plots.PLOTTERS))
        for program, files in tables.items():
            with self.subTest(program), tempfile.TemporaryDirectory() as tmp:
                drawn = []
                for name, columns, _ in files:
                    write_table(os.path.join(tmp, name), columns)
                for name, _, expected in files:
                    path = os.path.join(tmp, name)
                    self.assertEqual(plots.is_input(program, name), expected is not None, name)
                    if expected is None:
                        continue
                    series = "T" if program in ("multivariate", "geodesy", "transform", "helmert",
                                                 "network", "deformation", "sky", "orbit", "gnss",
                                                 "gnss_qc", "tropo", "iono") else "T_c"
                    images = [os.path.basename(p) for p in plots.render(program, path, tmp)]
                    self.assertEqual(images, [f"{program}_{series}_{k}.png" for k in expected])
                    drawn += images
                kinds = {plots.PLOTTERS[program].suffix(name[:-4]) for name, _, e in files if e}
                self.assertEqual(kinds, set(plots.PLOTTERS[program].suffixes))
                # Two tables of one run must not write the same image.
                self.assertEqual(len(drawn), len(set(drawn)))

    def test_network_without_coordinates(self):
        """A point without coordinates: a scheme; two measurements of one line are both seen."""
        from studio.plots import network
        with tempfile.TemporaryDirectory() as tmp:
            for x in ([480000, 480100, 480050], [480000, "nan", 480050]):
                path = os.path.join(tmp, "network_T_points.csv")
                write_table(path, {"point": ["A", "B", "C"], "role": ["fixed", "new", "new"],
                                   "x_m": x, "y_m": [1230000, 1230020, 1230100],
                                   "height_m": [1, 2, 3], "sigma_m": [0, 0.001, 0.001],
                                   "axes": ["yx"]})
                write_table(os.path.join(tmp, "network_T_observations.csv"),
                            {"from": ["A", "B", "B"], "to": ["B", "A", "C"],
                             "sigma_m": [0.001, 0.001, 0.002], "correction_m": [0, 0, 0],
                             "sigma_correction_m": [0.001, 0.001, 0], "test": ["ok"] * 3})
                ax = dict(network.figures(path))["network_map"].axes[0]
                schematic = "nan" in x
                self.assertEqual(ax.xaxis_inverted(), not schematic)
                self.assertEqual(len(ax.get_xticks()) == 0, schematic)
                bends = {a.arrowprops["connectionstyle"] for a in ax.texts if a.arrowprops}
                self.assertEqual(len(bends), 2)

    def test_deformation(self):
        """Only triangles that really deformed have a cross; without the points there is no map."""
        from studio.plots import deformation
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "deformation_T_strain.csv")
            write_table(path, epoch_strain())
            self.assertEqual(dict(deformation.figures(path)), {})
            points = os.path.join(tmp, "deformation_T_points.csv")
            write_table(points, epoch_points())
            ax = dict(deformation.figures(path))["strain"].axes[0]
            self.assertTrue(ax.xaxis_inverted() and ax.yaxis_inverted())
            self.assertEqual(sum(len(line.get_xdata()) == 2 for line in ax.lines), 2)
            ax = dict(deformation.figures(points))["movements"].axes[0]
            arrows = [a for a in ax.texts if getattr(a, "arrowprops", None)
                      and "color" in a.arrowprops]
            self.assertEqual(len(arrows), 3)

    def test_iono_without_maps_and_roti(self):
        from studio.plots import iono
        with tempfile.TemporaryDirectory() as tmp, plots.style.context():
            path = os.path.join(tmp, "iono_T_signals.csv")
            write_table(path, iono_signals("nan", "nan"))
            self.assertEqual([k for k, _ in iono.figures(path)], ["signals", "pierce_points"])

    def test_iono_map_without_global_maps(self):
        from studio.plots import iono, iono_map
        with tempfile.TemporaryDirectory() as tmp, plots.style.context():
            path = os.path.join(tmp, "iono_map_20240315_grid.csv")
            times = [60384 + k / 24 for k in range(25)]
            write_table(path, {"mjd_gps": [t for t in times for _ in range(4)], "lat_deg": [48, 48, 49, 49] * 25,
                               "lon_deg": [14, 15] * 50, "vtec_tecu": [20 + i % 7 for i in range(100)],
                               "sigma_tecu": ["nan"] * 100, "global_tecu": ["nan"] * 100})
            drawn = dict(iono.figures(path))
            self.assertEqual(list(drawn), ["tec_map"])
            shown = [ax for ax in drawn["tec_map"].axes if ax.get_visible() and "GPS time" in ax.get_title(loc="left") + ax.get_title()]
            self.assertEqual(len(shown), iono_map.MAX_MAPS)

    def test_tropo_without_pressure_and_official_solution(self):
        from studio.plots import tropo
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "tropo_T_intervals.csv")
            write_table(path, {"mjd_gps": MJD, "ztd_mm": MJD, "iwv_kg_m2": ["nan"] * len(MJD), "interval_min": [60]})
            self.assertEqual(list(tropo.figures(path)), [])
            path = os.path.join(tmp, "tropo_T_epochs.csv")
            write_table(path, {"mjd_gps": MJD, "ztd_mm": MJD, "sigma_ztd_mm": MJD})
            self.assertEqual([k for k, _ in tropo.figures(path)], ["zenith"])

    def test_gnss_qc_without_elevations(self):
        """With the NAV file only interruptions over the mask are counted, without it all of them."""
        from studio.plots import gnss_qc
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "gnss_qc_T_tracking.csv")
            for elevations, count in ((True, 2), (False, 3)):
                write_table(path, gnss_qc_tracking(elevations))
                fig = dict(gnss_qc.figures(path))["tracking_gps"]
                self.assertTrue(any(f"{count} interruptions" in t.get_text() for t in fig.texts))
                rows = [t.get_text() for t in fig.axes[0].get_yticklabels()]
                self.assertEqual(rows, ["G01", "G02"] if elevations else ["G01"])

    def test_orbit(self):
        """The track ends at the edge of the map, a pass over midnight is in two days."""
        import numpy as np
        from studio.plots import orbit
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "orbit_T_track.csv")
            write_table(path, orbit_track())
            ax = dict(orbit.figures(path))["ground_track"].axes[0]
            for line in ax.get_lines()[:2]:
                x = np.asarray(line.get_xdata(), dtype=float)
                self.assertLess(np.nanmax(np.abs(np.diff(x))), 30)
            self.assertEqual(max(np.nanmax(line.get_xdata()) for line in ax.get_lines()[:2]), 180)
            path = os.path.join(tmp, "orbit_T_passes.csv")
            write_table(path, orbit_passes())
            ax = dict(orbit.figures(path))["pass_times"].axes[0]
            self.assertEqual(len(ax.patches), 1 + 2 + 2)
            write_table(path, {**orbit_passes(), "satellite": [], "rise_mjd": [], "set_mjd": [],
                               "top_elevation_deg": []})
            self.assertEqual(list(orbit.figures(path)), [])
            path = os.path.join(tmp, "orbit_T_fit.csv")
            write_table(path, orbit_fit())
            shown = dict(orbit.figures(path))
            # The ellipse has no bar; the position that was left out does not stretch the axis.
            self.assertEqual(len(shown["fit_models"].axes[0].patches), 2)
            self.assertLess(shown["fit_residuals"].axes[0].get_ylim()[1], 1.0)
            path = os.path.join(tmp, "orbit_T_lagrange.csv")
            write_table(path, orbit_lagrange())
            shown = dict(orbit.figures(path))
            # The node goes on over 360 degrees in all the lines.
            for line in shown["mean_elements"].axes[3].get_lines():
                self.assertLess(np.nanmax(np.abs(np.diff(line.get_ydata()))), 1.5)
            self.assertEqual(len(shown["force_rates"].axes[0].get_yticklabels()), 2)
            write_table(path, orbit_lagrange(compared=False))
            self.assertEqual(len(dict(orbit.figures(path))["mean_elements"].axes[0].get_lines()), 1)

    def test_sky(self):
        """Night, twilight and day of the polar regions; paths of the southern hemisphere."""
        import numpy as np
        from studio.plots import sky
        from studio.plots.table import Table
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "sky_T_days.csv")
            write_table(path, sky_days())
            light = sky.light(Table(path, ("date",), "loki_sky"))
            noon, late = light[light.shape[0] // 2], light[0]
            self.assertEqual(list(noon), [3, 4, 4, 4, 4])     # civil twilight, then the day
            self.assertEqual(late[4], 4)                      # sunset 24.4 h belongs to the next day
            self.assertEqual(late[2], 2)                      # nothing is darker than nautical twilight
            self.assertTrue(np.all(light[:, 4] == 4))
            path = os.path.join(tmp, "sky_T_paths.csv")
            for latitude, centre in ((48, 180), (-30, 0)):
                write_table(path, sky_paths(latitude))
                ax = dict(sky.figures(path))["sun_paths"].axes[0]
                self.assertAlmostEqual(sum(ax.get_xlim()) / 2, centre)

    def test_sun_sights(self):
        """Azimuths around the north; an ellipse turned to the north-east."""
        from studio.plots import sky
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "sky_T_azimuth.csv")
            write_table(path, sky_azimuth())
            ax = dict(sky.figures(path))["target"].axes[0]
            self.assertLess(max(abs(v) for v in ax.get_ylim()), 300)
            path = os.path.join(tmp, "sky_T_position.csv")
            write_table(path, sky_position())
            ax = dict(sky.figures(path))["position"].axes[0]
            (ellipse,) = ax.patches
            self.assertTrue(45 < ellipse.angle % 180 < 90)      # longer to the north, positive correlation
            self.assertGreater(ellipse.width, ellipse.height)

    def test_crust_load(self):
        """Arrows point to the load also with the axes of S-JTSK; an uplift has two colours."""
        from studio.plots import deformation
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "deformation_T_map.csv")
            for axes, sign in (("en", 1), ("yx", -1)):
                write_table(path, load_map(axes))
                ax = dict(deformation.figures(path))["horizontal"].axes[0]
                self.assertEqual(ax.xaxis_inverted(), axes == "yx")
                arrows = next(c for c in ax.collections if hasattr(c, "U"))
                self.assertGreater(sign * arrows.U[0], 0)     # node with the smallest x
            write_table(os.path.join(tmp, "deformation_T_sites.csv"),
                        {"point": ["in", "out"], "x_m": [1, 99], "y_m": [1, 1], "up_m": [0, 0],
                         "movement_x_m": [0, 0], "movement_y_m": [0, 0]})
            ax = dict(deformation.figures(path))["subsidence"].axes[0]
            names = {a.get_text() for a in ax.texts}
            self.assertIn("in", names)
            self.assertNotIn("out", names)

    def test_mining(self):
        """The final maps use only the final rows; the development in time shows 6 points."""
        from studio.plots import deformation
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "deformation_T_ground.csv")
            table = mine_map()
            write_table(path, table)
            drawn = dict(deformation.figures(path))
            shown = drawn["mine_subsidence"].axes[0].collections[0].get_array()
            self.assertAlmostEqual(float(shown.max()), max(table["subsidence_m"]))
            titles = [ax.get_title() for ax in drawn["mine_development"].axes]
            self.assertEqual([t.split(":")[0] for t in titles[:2]], ["2025-01-01", "final"])
            write_table(path, {k: v[30:] if len(v) > 1 else v for k, v in table.items()})
            self.assertNotIn("mine_development", dict(deformation.figures(path)))

    def test_plates(self):
        """The Pacific is not cut at 180 degrees; a wrong station does not hide the others."""
        from studio.plots import deformation
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "deformation_T_stations.csv")
            write_table(path, plate_stations())
            ax = dict(deformation.figures(path))["plate_differences"].axes[0]
            west, east = ax.get_xlim()
            self.assertLess(east - west, 60)
            texts = [t.get_text() for t in ax.texts]
            self.assertIn("S3 (50 mm)", texts)
            self.assertNotIn("own", texts)          # it has no velocity

    def test_tides(self):
        """One point has no comparison, the ocean is drawn only when it was computed, 6 points fit."""
        from studio.plots import deformation
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "deformation_T_tide.csv")
            write_table(path, tide_series(points=("A",), ocean=False))
            drawn = dict(deformation.figures(path))
            self.assertNotIn("tide_up", drawn)
            labels = [line.get_label() for line in drawn["tide_causes"].axes[0].lines]
            self.assertIn("Moon", labels)
            self.assertNotIn("Ocean", labels)
            time = drawn["tide_causes"].axes[0].lines[1].get_xdata()
            self.assertLessEqual(len(time), 3 * 24 + 1)
            write_table(path, tide_series(points=tuple("ABCDEFGH"), days=4))
            drawn = dict(deformation.figures(path))
            self.assertEqual(len(drawn["tide_up"].axes), 6)
            self.assertIn("first 6 of 8", " ".join(t.get_text() for t in drawn["tide_up"].texts))

    def test_horizontal_network(self):
        """Fixed points have no ellipse; a left out value outside the axis is written there."""
        from studio.plots import network
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "network_T_positions.csv")
            lines = os.path.join(tmp, "network_T_measurements.csv")
            write_table(path, plan_points())
            write_table(lines, plan_measurements())
            ax = dict(network.figures(path))["plan"].axes[0]
            self.assertTrue(ax.xaxis_inverted() and ax.yaxis_inverted())
            self.assertEqual({t.get_text() for t in ax.texts}, {"A", "B", "C"})
            figures = dict(network.figures(lines))
            self.assertIn("\u221220.0", [t.get_text() for t in figures["residuals"].axes[0].texts])
            self.assertEqual(len(figures["reliability"].axes), 2)

    def test_plan_of_a_network(self):
        """Nothing is measured: no corrections, lines without a check are marked."""
        from studio.plots import network
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "network_T_plan_positions.csv")
            lines = os.path.join(tmp, "network_T_plan_measurements.csv")
            write_table(path, {**spatial_points(), "task": ["plan"]})
            write_table(lines, {k: v for k, v in {
                **plan_measurements(), "redundancy": [0, 0.2, 0.6, 0.7],
                "test": ["cannot be tested", "planned", "planned", "planned"]}.items()
                if not k.startswith("correction")})
            figures = dict(network.figures(path))
            legend = [t.get_text() for t in figures["plan"].legends[0].get_texts()]
            self.assertIn("nothing checks a measurement", legend)
            self.assertNotIn("measured line", legend)
            self.assertEqual([name for name, _ in network.figures(lines)], ["reliability"])

    def test_network_in_space(self):
        """Three components of a vector, and no bars for a fixed point."""
        from studio.plots import network
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "network_T_positions.csv")
            lines = os.path.join(tmp, "network_T_measurements.csv")
            write_table(path, spatial_points())
            write_table(lines, {**plan_measurements(), "type": ["distance", "height", "zenith", "vector"],
                                "correction_3": ["nan", "nan", "nan", 3],
                                "sigma_correction_3": ["nan", "nan", "nan", 2]})
            figures = dict(network.figures(path))
            self.assertIn("middle", figures["plan"].axes[0].get_xlabel())
            self.assertEqual(len(figures["spatial_accuracy"].axes[0].patches), 6)
            drawn = dict(network.figures(lines))["residuals"].axes[0].lines
            self.assertIn(1.5, [float(y) for line in drawn for y in line.get_ydata()])

    def test_helmert_in_a_plane(self):
        from studio.plots import helmert
        with tempfile.TemporaryDirectory() as tmp:
            for axes in ("en", "yx"):
                path = os.path.join(tmp, f"helmert_{axes}_points.csv")
                write_table(path, {"point": ["A", "B", "C"], "role": ["identical"] * 3,
                                   "x_m": [480000, 480100, 480050],
                                   "y_m": [1230000, 1230020, 1230100],
                                   **{f"{s}residual_{k}_m": [0.01, -0.02, 0.01]
                                      for s in ("", "sigma_") for k in "xy"},
                                   "axes": [axes]})
                figures = dict(helmert.figures(path))
                ax = figures["residual_map"].axes[0]
                self.assertEqual((ax.xaxis_inverted(), ax.yaxis_inverted()),
                                 (axes == "yx", axes == "yx"))
                self.assertEqual(len(figures["residuals"].axes), 2)

    def test_frame_shift(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "transform_F_points.csv")
            write_table(path, {"point": [1, 2], "out_1": [4e6, 4.1e6], "out_2": [1e6, 1.1e6],
                               "out_3": [4.8e6, 4.7e6], "frame_shift_e_m": [-0.6, -0.61],
                               "frame_shift_n_m": [-0.5, -0.49], "frame_shift_u_m": [0, 0.01],
                               "input_system": ["ECEF"], "output_system": ["ECEF"],
                               "input_frame": ["ITRF2020"], "output_frame": ["ETRF2000"],
                               "input_epoch": [2024.2], "output_epoch": [2024.2]})
            images = [os.path.basename(p) for p in plots.render("transform", path, tmp)]
            self.assertEqual(images, ["transform_F_points.png", "transform_F_frame_shift.png"])

    def test_sjtsk_plan_has_north_at_the_top(self):
        from studio.plots import transform
        from studio.plots.table import Table
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "transform_J_points.csv")
            write_table(path, {"point": [1, 2], "out_1": [574239.5, 342522.3],
                               "out_2": [1280109.8, 1184092.1], "out_3": [156.1, 2457.3],
                               "ellipse_a_m": [0.02, 0.03], "ellipse_b_m": [0.01, 0.01],
                               "ellipse_azimuth_deg": [30, 60], "confidence": [0.95],
                               "input_system": ["ECEF"], "output_system": ["JTSK"],
                               "output_projection": ["S-JTSK (SK)"], "output_axes": ["yx"],
                               "output_heights": ["Bpv"]})
            plan, height = transform.points("J", Table(path, ("point",), "loki_transform")).axes
            self.assertEqual((plan.get_xlabel(), plan.get_ylabel()), ("Y [m]", "X [m]"))
            self.assertTrue(plan.xaxis_inverted() and plan.yaxis_inverted())
            self.assertIn("Bpv", height.get_title(loc="left") + height.get_title())

    def test_map_distortion(self):
        base = {"point": [1, 2], "out_1": [5e5, 6e5], "out_2": [5.3e6, 5.4e6], "out_3": [200, 300],
                "scale_max": [1.001, 1.002], "area_scale": [1, 1],
                "angular_distortion_deg": [0.1, 0.2], "convergence_deg": [0, 1],
                "height_factor": [0.9999, 0.9999], "input_system": ["GEOD"],
                "output_system": ["LAEA"], "output_projection": ["LAEA"]}
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "transform_M_points.csv")
            for smallest in ([0.999, 0.998], base["scale_max"]):      # LAEA, then conformal
                write_table(path, {**base, "scale_min": smallest})
                images = [os.path.basename(p) for p in plots.render("transform", path, tmp)]
                self.assertEqual(images, ["transform_M_points.png", "transform_M_distortion.png"])

    def test_wrong_table_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "multivariate_T_pca.csv")
            write_table(path, {"a": [1]})
            with self.assertRaisesRegex(ValueError, "missing columns: mjd, score_1"):
                plots.render("multivariate", path, tmp)

    def test_table_columns_keep_their_own_length(self):
        from studio.plots.table import Table
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "t.csv")
            write_table(path, {"x": [1, "nan", 3], "name": ["a"], "s_1": [5], "s_2": [6, 7]})
            t = Table(path, ("x",), "loki_test")
        self.assertEqual(len(t["x"]), 3)
        self.assertEqual(t.text("name"), ["a"])
        self.assertEqual([len(v) for v in t.numbered("s_")], [1, 2])
        self.assertEqual(t.scalar("s_1"), 5)
        self.assertNotIn("missing", t)

    def test_minus_signs(self):
        from studio.plots import style
        self.assertEqual(style.minus("2024-03-15: -1.5 and 2e-05, C1-P1"),
                         "2024-03-15: \N{MINUS SIGN}1.5 and 2e\N{MINUS SIGN}05, C1-P1")

    def test_partial_autocorrelation_of_ar1(self):
        import numpy as np
        from studio.plots import series
        pacf = series._pacf(0.8 ** np.arange(6))
        self.assertAlmostEqual(pacf[1], 0.8)
        self.assertTrue(np.allclose(pacf[2:], 0))

    def test_helmert_curve(self):
        import numpy as np
        from studio.plots import transform
        x, y = transform.helmert_curve(np.diag([25.0, 4.0]), 2.0,
                                       np.array([0, np.pi / 2, np.pi / 4]))
        # Along the axes twice the standard deviations 5 and 2, between them sqrt((25 + 4) / 2).
        self.assertTrue(np.allclose(np.hypot(x, y), [10, 4, 2 * np.sqrt(14.5)]))

    def test_chi_square_quantiles(self):
        import numpy as np
        from studio.plots import multivariate
        # Table values of the chi-square distribution.
        for k, p, expected in ((2, 0.95, 5.991), (6, 0.5, 5.348), (10, 0.99, 23.209)):
            self.assertAlmostEqual(
                float(multivariate._chi2_quantile(np.array([p]), k)[0]), expected, delta=0.02)


class CsvNamesTest(unittest.TestCase):
    def test_which_files_belong_to_a_program(self):
        for program, name, expected in (
                ("homogeneity", NAME, True),
                ("homogeneity", "TEST_col_3_outlier.csv", False),
                ("outlier", "TEST_col_3_outlier.csv", True),
                ("outlier", "TEST_col_3_hat_matrix.csv", True),
                ("outlier", NAME, False),
                ("filter", "filter_TEST_col_3.csv", True),
                ("spatial", "spatial_A_b_points.csv", False),
                ("evt", "evt_A_b_return_levels.csv", False)):
            self.assertEqual(plots.is_input(program, name), expected, (program, name))

    def test_series_name(self):
        self.assertEqual(plots.PLOTTERS["outlier"].series_name("A_b_hat_matrix"), "A_b")
        self.assertEqual(plots.PLOTTERS["homogeneity"].series_name("homogeneity_A_b"), "A_b")
        self.assertEqual(plots.PLOTTERS["ssa"].series_name("A_b_ssa_components"), "A_b")


class GnuplotOffTest(unittest.TestCase):
    CONFIG = {"input": {"file": "x"},
              "plots": {"output_format": "pdf", "enabled": {"acf": True, "my_flag": True}}}

    def test_all_flags_off_and_the_rest_kept(self):
        out = plots.without_gnuplot("homogeneity", self.CONFIG)
        self.assertEqual(out["input"], {"file": "x"})
        self.assertEqual(out["plots"]["output_format"], "pdf")
        flags = out["plots"]["enabled"]
        self.assertFalse(any(flags.values()))
        self.assertTrue({"my_flag", "leverage_plot", "change_points"} <= set(flags))
        self.assertTrue(self.CONFIG["plots"]["enabled"]["acf"])      # the original stays

    def test_flags_read_directly_from_plots(self):
        out = plots.without_gnuplot("kalman", {"plots": {"kalman_gain": True}})["plots"]
        self.assertIs(out["kalman_gain"], False)
        self.assertIs(out["kalman_forecast"], False)            # not in the config: it is on
        self.assertIs(out["enabled"]["acf"], False)

    def test_gnss_figures(self):
        config = {"gnss": {"station": "GOPE", "figures": {"dop": True}}}
        gnss = plots.without_gnuplot("gnss", config)["gnss"]
        self.assertEqual(gnss["station"], "GOPE")
        self.assertIs(gnss["figures"]["dop"], False)
        self.assertIs(gnss["figures"]["ppp"]["diagnostics"], False)

    def test_every_flag_of_the_programs_is_listed(self):
        """Flags come from the C++ config loaders, so a new one cannot be forgotten."""
        libs = os.path.join(os.path.dirname(GUI), "libs")
        for program in plots.PLOTTERS:
            library = "geodesy" if program in ("transform", "helmert", "network",
                                                  "deformation", "sky", "orbit") else "gnss" if program in ("tropo", "iono") else program.split("_")[0]
            stem = "gnssQc" if program == "gnss_qc" else program
            path = os.path.join(libs, f"loki_{library}", "src", f"{stem}ConfigLoader.cpp")
            with open(path, encoding="utf-8") as f:
                source = f.read()
            if program == "gnss":
                known = {k for part in (plots._GNSS_FIGURES, plots._GNSS_FIGURES["spp"],
                                        plots._GNSS_FIGURES["ppp"], plots._GNSS_FIGURES["rtk"])
                         for k in part}
                found = re.findall(r'\b(?:f|fs|fp|fr)\.value\("(\w+)"', source)
            else:
                known = {*plots.GNUPLOT_REPLACED[program], "enabled"}
                parts = re.split(r"\w+PlotConfig \w+::parsePlots\(", source)[1:]
                body = "".join(p.split("\n}")[0] for p in parts)
                found = re.findall(r'contains\("(\w+)"', body)
                self.assertTrue(found or program in ("stationarity", "transform", "helmert", "network",
                                                   "deformation", "sky", "orbit", "gnss_qc", "tropo", "iono"), program)
            self.assertEqual(set(found) - known, set(), program)

    def test_gnuplot_stays_without_matplotlib(self):
        with mock.patch.object(plots, "missing_packages", return_value="No module"):
            self.assertIs(plots.without_gnuplot("homogeneity", self.CONFIG), self.CONFIG)

    def test_run_config_has_the_plots_off(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = Run(mods.get("homogeneity"), make_settings(tmp), self.CONFIG)
            with open(run.config_path, encoding="utf-8") as f:
                self.assertFalse(json.load(f)["plots"]["enabled"]["acf"])


class WithoutMatplotlibTest(unittest.TestCase):
    def test_run_goes_on_and_log_explains(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = Run(mods.get("homogeneity"), make_settings(tmp), {})
            with mock.patch.object(plots, "missing_packages", return_value="No module"):
                run._draw_plots([{"name": NAME, "path": os.path.join(tmp, NAME)}])
            self.assertIn("Python plots skipped", run.lines[-1])
            self.assertIn(plots.REQUIREMENTS, run.lines[-1])


if __name__ == "__main__":
    unittest.main()
