"""Tests of the Python plots (studio.plots). Skipped when matplotlib is missing."""

import json
import math
import os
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


class CsvNamesTest(unittest.TestCase):
    def test_which_files_belong_to_a_program(self):
        for program, name, expected in (
                ("homogeneity", NAME, True),
                ("homogeneity", "TEST_col_3_outlier.csv", False),
                ("outlier", "TEST_col_3_outlier.csv", True),
                ("outlier", "TEST_col_3_hat_matrix.csv", True),
                ("outlier", NAME, False),
                ("filter", "filter_TEST_col_3.csv", False)):
            self.assertEqual(plots.is_input(program, name), expected, (program, name))

    def test_series_name(self):
        self.assertEqual(plots.PLOTTERS["outlier"].series_name("A_b_hat_matrix"), "A_b")
        self.assertEqual(plots.PLOTTERS["homogeneity"].series_name("homogeneity_A_b"), "A_b")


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

    def test_flags_cover_the_program_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg = mods.load_default_config(mods.get("homogeneity"), make_settings(tmp))
        self.assertTrue(set(cfg["plots"]["enabled"])
                        <= set(plots.GNUPLOT_REPLACED["homogeneity"]))

    def test_other_programs_keep_gnuplot(self):
        self.assertIs(plots.without_gnuplot("outlier", self.CONFIG), self.CONFIG)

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
