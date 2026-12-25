"""
Tests of LOKI Studio (standard library unittest).

    python -m unittest discover -s gui/tests -v
"""

import gzip
import json
import os
import shutil
import stat
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from unittest import mock

GUI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, GUI)

from studio import history  # noqa: E402
from studio import modules as mods  # noqa: E402
from studio import plots  # noqa: E402
from studio import projects  # noqa: E402
from studio import results  # noqa: E402
from studio import settings as st  # noqa: E402
from studio.runner import Runner  # noqa: E402
from studio.server import App, make_handler  # noqa: E402
from http.server import ThreadingHTTPServer  # noqa: E402

ROOT = os.path.dirname(GUI)


def make_settings(tmp: str, build: str = "") -> st.Settings:
    path = os.path.join(tmp, "s.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump({"loki_root": ROOT, "workspace": os.path.join(tmp, "ws"),
                   "build_dir": build or os.path.join(tmp, "build")}, f)
    os.makedirs(os.path.join(tmp, "ws", "INPUT"), exist_ok=True)
    return st.load(path, local="")


class RegistryTest(unittest.TestCase):
    def test_every_module_has_its_config(self):
        for m in mods.MODULES:
            p = os.path.join(ROOT, "config", m.config)
            self.assertTrue(os.path.isfile(p), p)
            with open(p, encoding="utf-8") as f:
                cfg = json.load(f)
            if m.input_key:
                node = cfg
                for k in m.input_key.split("."):
                    self.assertIn(k, node, f"{m.id}: {m.input_key}")
                    node = node[k]

    def test_every_module_has_an_app_dir(self):
        for m in mods.MODULES:
            self.assertTrue(os.path.isdir(os.path.join(ROOT, "apps", m.app_dir)), m.app_dir)

    def test_generated_hints_are_up_to_date(self):
        import subprocess
        r = subprocess.run([sys.executable, os.path.join(GUI, "tools", "make_hints.py"), "--check"],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_every_module_gets_help_text(self):
        for m in mods.MODULES:
            self.assertTrue(any("help" in h for h in mods.hints(m).values()), m.id)

    def test_hint_options_contain_default_value(self):
        # Only the modules whose configs were checked against the C++ parser.
        for m in (mods.get("outlier"),):
            with open(os.path.join(ROOT, "config", m.config), encoding="utf-8") as f:
                cfg = json.load(f)
            for key, h in mods.hints(m).items():
                node = cfg
                for k in key.split("."):
                    node = node.get(k) if isinstance(node, dict) else None
                if node is not None and "options" in h:
                    self.assertIn(node, h["options"], f"{m.id}: {key}")


class SettingsTest(unittest.TestCase):
    def test_paths_and_problems(self):
        with tempfile.TemporaryDirectory() as tmp:
            s = make_settings(tmp)
            self.assertEqual(s.loki_root, st.norm(ROOT))
            self.assertTrue(any("build_dir" in p for p in s.problems))
            self.assertEqual(s.env()[st.WORKSPACE_ENV_VAR], s.workspace)


    def test_missing_gnuplot_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            old = os.environ.get("PATH", "")
            os.environ["PATH"] = tmp
            try:
                for reason in ("No module named 'matplotlib'", ""):
                    with mock.patch.object(plots, "missing_packages", return_value=reason):
                        s = make_settings(tmp)
                    # With matplotlib Studio does not need gnuplot.
                    self.assertEqual(any("gnuplot" in p for p in s.problems), bool(reason))
            finally:
                os.environ["PATH"] = old


    def test_package_paths_are_relative_to_loki_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            os.makedirs(os.path.join(tmp, "config"))
            os.makedirs(os.path.join(tmp, "samples", "INPUT"))
            with open(os.path.join(tmp, "samples", "INPUT", "a.txt"), "w") as f:
                f.write("1")
            path = os.path.join(tmp, "s.json")
            with open(path, "w", encoding="utf-8") as f:
                json.dump({"loki_root": tmp, "workspace": "~/LOKI_WS", "samples_dir": "samples",
                           "build_dir": "programs", "extra_path": ["programs/dll"]}, f)
            home = {"HOME": tmp, "USERPROFILE": tmp}
            with mock.patch.dict(os.environ, home):
                s = st.load(path, local="")
                self.assertEqual(s.extra_path, [st.norm(os.path.join(tmp, "programs", "dll"))])
                self.assertEqual(s.env()["LOKI_ROOT"], st.norm(tmp))
                self.assertEqual(s.base_workspace, st.norm(os.path.join(tmp, "LOKI_WS")))
                self.assertTrue(st.create_workspace(s))
                copied = os.path.join(tmp, "LOKI_WS", "INPUT", "a.txt")
                self.assertTrue(os.path.isfile(copied))
                os.remove(copied)
                self.assertFalse(st.create_workspace(s))    # never touches an existing one
                self.assertFalse(os.path.exists(copied))


class ResultsTest(unittest.TestCase):
    def test_inside(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertTrue(results.inside(os.path.join(tmp, "a", "b.png"), tmp))
            self.assertFalse(results.inside(os.path.join(tmp, "..", "x"), tmp))

    def test_collect_only_new_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            img = os.path.join(tmp, "OUTPUT", "IMG")
            os.makedirs(img)
            old = os.path.join(img, "old.png")
            open(old, "w").close()
            os.utime(old, (time.time() - 100, time.time() - 100))
            open(os.path.join(img, "new.png"), "w").close()
            open(os.path.join(img, ".tmp_x.png"), "w").close()
            names = [f["name"] for f in results.collect(tmp, time.time() - 10)["images"]]
            self.assertEqual(names, ["new.png"])

    def test_read_series(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "a.csv")
            with open(p, "w", encoding="utf-8") as f:
                f.write("mjd;utc;value\n60000.0;2023-02-25 00:00:00;1.5\n60000.5;x;nan\n")
            d = results.read_series(p)
            self.assertEqual(d["header"], ["mjd", "utc", "value"])
            self.assertEqual(d["numeric"], [True, False, True])
            self.assertEqual(d["columns"][0], [60000.0, 60000.5])
            self.assertEqual(d["columns"][1], [])
            self.assertEqual(d["columns"][2], [1.5, None])


class RinexTest(unittest.TestCase):
    HEAD = ("     3.04           OBSERVATION DATA    M                   RINEX VERSION / TYPE\n"
            "  2025     2    28    12    34   56.5000000     GPS         TIME OF FIRST OBS\n"
            "                                                            END OF HEADER\n")

    def date(self, name, text, opener=open):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, name)
            with opener(p, "wt") as f:
                f.write(text)
            r = results.preview(p)
            self.assertEqual(r["lines"][0], text.splitlines()[0])
            return r["obs"]["start"]

    def test_day_from_header(self):
        self.assertEqual(self.date("a.rnx", self.HEAD), "2025-02-28T12:34:56.500000")
        self.assertEqual(self.date("a.rnx.gz", self.HEAD, gzip.open), "2025-02-28T12:34:56.500000")
        crx = "3.0                 COMPACT RINEX FORMAT                    CRINEX VERS   / TYPE\n"
        self.assertEqual(self.date("a.crx", crx + self.HEAD), "2025-02-28T12:34:56.500000")

    def test_listing_marks_observation_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in (("a_obs.rin", self.HEAD), ("a_nav.rin", "     3.04           N: GNSS NAV DATA\n")):
                with open(os.path.join(tmp, name), "w") as f:
                    f.write(text)
            files = {f["name"]: f["obs"]["start"] for f in results.list_dir(tmp, rinex=True)["files"]}
            self.assertEqual(files, {"a_obs.rin": "2025-02-28T12:34:56.500000", "a_nav.rin": None})
            self.assertNotIn("obs", results.list_dir(tmp)["files"][0])

    def test_last_observation_and_second_60(self):
        last = "  2025     2    28    12    59   60.0000000     GPS         TIME OF LAST OBS\n"
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "a.rnx")
            with open(p, "w") as f:
                f.write(self.HEAD.replace(" " * 60 + "END", last + " " * 60 + "END"))
            self.assertEqual(results.rinex_obs_span(p)["end"], "2025-02-28T13:00:00")

    def test_other_files_have_no_day(self):
        self.assertIsNone(self.date("a.txt", "1990-01-01 00:00:00 0.098\n"))
        self.assertIsNone(self.date("a.rnx", self.HEAD.replace("  2025 ", "  abcd ")))


class HistoryTest(unittest.TestCase):
    def test_archive_listing_and_prune(self):
        with tempfile.TemporaryDirectory() as ws:
            csv_dir = os.path.join(ws, "OUTPUT", "CSV")
            os.makedirs(csv_dir)
            src = os.path.join(csv_dir, "x_outlier.csv")
            with open(src, "w") as f:
                f.write("mjd;v\n1;2\n")
            os.makedirs(history.runs_dir(ws))
            t0 = time.mktime((2026, 1, 1, 0, 0, 0, 0, 0, -1))
            for i in range(history.KEEP_RUNS + 2):
                t = t0 + i
                cfg = os.path.join(history.runs_dir(ws), f"outlier_{history.stamp(t)}.json")
                open(cfg, "w").close()
                history.archive(ws, "outlier", t, "done", [{"name": "x_outlier.csv", "path": src}], cfg)
            runs = history.listing(ws, "outlier")
            self.assertEqual(len(runs), history.KEEP_RUNS)
            self.assertEqual(runs[0]["id"], f"outlier_{history.stamp(t0 + history.KEEP_RUNS + 1)}")
            self.assertEqual([c["name"] for c in runs[0]["csv"]], ["x_outlier.csv"])
            self.assertFalse(os.path.exists(os.path.join(
                history.runs_dir(ws), f"outlier_{history.stamp(t0)}.json")))
            self.assertEqual(history.listing(ws, "filter"), [])


class ProjectsTest(unittest.TestCase):
    PPP = {"gnss": {"task": "ppp", "ppp": {"enabled": True, "antex_file": ""},
                    "download": {"data_dir": "INPUT/GNSS/gnss_data"}}}

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)

    def open(self, name):
        projects.activate(make_settings(self.tmp), name)
        return make_settings(self.tmp)

    def add_antex(self, workspace, text="antex"):
        f = os.path.join(workspace, "INPUT", "GNSS", "gnss_data", "antex", "igs20.atx")
        os.makedirs(os.path.dirname(f), exist_ok=True)
        with open(f, "w") as fh:
            fh.write(text)
        return f

    def test_without_project_the_workspace_is_unchanged(self):
        s = make_settings(self.tmp)
        self.assertEqual(s.workspace, st.norm(os.path.join(self.tmp, "ws")))
        self.assertEqual([p["name"] for p in projects.listing(s)], [""])
        self.assertFalse(os.path.exists(s.projects_dir))

    def test_create_and_open(self):
        s = make_settings(self.tmp)
        path = projects.create(s, "Kinematic", "Train campaign", gnss=True)
        for d in ("INPUT/GNSS/gnss_data/sp3", "INPUT/GNSS/campaign", "OUTPUT/IMG", "CONFIG"):
            self.assertTrue(os.path.isdir(os.path.join(path, d)), d)
        projects.create(s, "Test")
        self.assertFalse(os.path.exists(os.path.join(s.projects_dir, "Test", "INPUT", "GNSS")))
        self.assertEqual([p["name"] for p in projects.listing(s)], ["", "Kinematic", "Test"])
        self.assertEqual(projects.listing(s)[1]["description"], "Train campaign")
        s = self.open("Kinematic")
        self.assertEqual((s.project, s.workspace), ("Kinematic", path))
        self.assertEqual(s.env()[st.WORKSPACE_ENV_VAR], path)
        s = self.open("")
        self.assertEqual(s.workspace, s.base_workspace)

    def test_bad_and_duplicate_names(self):
        s = make_settings(self.tmp)
        projects.create(s, "Test")
        for bad in ("", "..", "a/b", "a b", "\u017eeleznica", "CON", "com1", "test", "-x"):
            with self.assertRaises(ValueError, msg=bad):
                projects.create(s, bad)

    def test_missing_active_project_falls_back(self):
        s = make_settings(self.tmp)
        projects.create(s, "Test")
        self.open("Test")
        shutil.rmtree(os.path.join(s.projects_dir, "Test"))
        s = make_settings(self.tmp)
        self.assertEqual((s.project, s.workspace), ("", s.base_workspace))
        self.assertTrue(any("'Test' was not found" in p for p in s.problems))
        with open(os.path.join(s.projects_dir, st.ACTIVE_FILE), "w") as f:
            f.write('{"active": "../.."}')
        self.assertEqual(make_settings(self.tmp).project, "")

    def test_antex_is_shared_without_a_second_copy(self):
        s = make_settings(self.tmp)
        src = self.add_antex(s.base_workspace)
        projects.create(s, "Kinematic", gnss=True)
        s = self.open("Kinematic")
        self.assertIn("linked", projects.share_antex(s, self.PPP))
        dest = os.path.join(s.workspace, "INPUT", "GNSS", "gnss_data", "antex", "igs20.atx")
        self.assertTrue(os.path.samefile(src, dest))
        self.assertIsNone(projects.share_antex(s, self.PPP))     # already there
        shutil.rmtree(s.workspace)                               # project deleted
        self.assertTrue(os.path.isfile(src))

    def test_antex_is_copied_when_links_are_not_possible(self):
        s = make_settings(self.tmp)
        src = self.add_antex(s.base_workspace)
        projects.create(s, "Kinematic", gnss=True)
        s = self.open("Kinematic")
        with mock.patch("os.link", side_effect=OSError):
            self.assertIn("copied", projects.share_antex(s, self.PPP))
        dest = os.path.join(s.workspace, "INPUT", "GNSS", "gnss_data", "antex", "igs20.atx")
        self.assertFalse(os.path.samefile(src, dest))
        self.assertEqual(os.listdir(os.path.dirname(dest)), ["igs20.atx"])

    def test_antex_is_not_touched_when_not_needed(self):
        s = make_settings(self.tmp)
        self.add_antex(s.base_workspace)
        projects.create(s, "P")
        s = self.open("P")
        for cfg in ({}, {"gnss": {"task": "spp"}},
                    {"gnss": {"task": "ppp", "ppp": {"enabled": True, "antex_file": "x.atx"}}}):
            self.assertIsNone(projects.share_antex(s, cfg))


@unittest.skipIf(sys.platform.startswith("win"), "fake binary is a shell script")
class RunnerTest(unittest.TestCase):
    def test_run_fake_binary(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe_dir = os.path.join(tmp, "build", "apps", "loki_outlier")
            os.makedirs(exe_dir)
            exe = os.path.join(exe_dir, "loki_outlier")
            with open(exe, "w") as f:
                f.write("#!/bin/sh\necho \"config=$1\"\necho \"ws=$LOKI_WORKSPACE\"\n"
                        "touch \"$LOKI_WORKSPACE/OUTPUT/IMG/outlier_x.png\"\n"
                        "echo 'mjd;v' > \"$LOKI_WORKSPACE/OUTPUT/CSV/outlier_x.csv\"\n")
            os.chmod(exe, os.stat(exe).st_mode | stat.S_IEXEC)
            s = make_settings(tmp)
            run = Runner(s).start("outlier", {"workspace": "..", "input": {"file": "x"}})
            for _ in range(100):
                if run.status not in ("starting", "running"):
                    break
                time.sleep(0.05)
            snap = run.snapshot()
            self.assertEqual(snap["status"], "done", snap)
            self.assertTrue(any(l.startswith("config=") for l in snap["lines"]))
            self.assertIn("ws=" + s.workspace, snap["lines"])
            self.assertEqual([f["name"] for f in snap["outputs"]["images"]], ["outlier_x.png"])
            with open(run.config_path, encoding="utf-8") as f:
                self.assertEqual(json.load(f)["input"]["file"], "x")
            runs = history.listing(s.workspace, "outlier")
            self.assertEqual([c["name"] for c in runs[0]["csv"]], ["outlier_x.csv"])


    def test_download_passes_the_flag_and_is_not_archived(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe_dir = os.path.join(tmp, "build", "apps", "loki_gnss")
            os.makedirs(exe_dir)
            exe = os.path.join(exe_dir, "loki_gnss")
            with open(exe, "w") as f:
                f.write("#!/bin/sh\necho \"args=$2\"\n")
            os.chmod(exe, os.stat(exe).st_mode | stat.S_IEXEC)
            s = make_settings(tmp)
            run = Runner(s).start("gnss", {}, download=True)
            for _ in range(100):
                if run.status not in ("starting", "running"):
                    break
                time.sleep(0.05)
            self.assertEqual(run.status, "done")
            self.assertIn("args=--download-only", run.snapshot()["lines"])
            self.assertEqual(history.listing(s.workspace, "gnss"), [])
            with self.assertRaises(ValueError):
                Runner(s).start("outlier", {}, download=True)

    def test_stop_kills_child_holding_the_pipe(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe_dir = os.path.join(tmp, "build", "apps", "loki_outlier")
            os.makedirs(exe_dir)
            exe = os.path.join(exe_dir, "loki_outlier")
            with open(exe, "w") as f:
                f.write("#!/bin/sh\necho start\nsleep 30\n")
            os.chmod(exe, os.stat(exe).st_mode | stat.S_IEXEC)
            run = Runner(make_settings(tmp)).start("outlier", {})
            time.sleep(0.3)
            t0 = time.time()
            run.stop()
            while run.status in ("starting", "running") and time.time() - t0 < 10:
                time.sleep(0.05)
            self.assertEqual(run.status, "stopped")
            self.assertLess(time.time() - t0, 5)

    def test_snapshot_offsets_survive_trimming(self):
        with tempfile.TemporaryDirectory() as tmp:
            from studio import runner as rn
            run = rn.Run(mods.get("outlier"), make_settings(tmp), {})
            for i in range(rn.MAX_LINES + 10):
                run._add(str(i))
            snap = run.snapshot(rn.MAX_LINES + 5)
            self.assertEqual(snap["lines"], [str(i) for i in range(rn.MAX_LINES + 5, rn.MAX_LINES + 10)])
            self.assertEqual(snap["next"], rn.MAX_LINES + 10)


class ServerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cls.app = App(make_settings(cls.tmp), loader=lambda: make_settings(cls.tmp))
        cls.httpd = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(cls.app))
        cls.app.httpd = cls.httpd
        cls.url = f"http://127.0.0.1:{cls.httpd.server_port}"
        threading.Thread(target=cls.httpd.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.httpd.server_close()
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def get(self, path):
        with urllib.request.urlopen(self.url + path) as r:
            return json.loads(r.read())

    def post(self, path, body):
        req = urllib.request.Request(self.url + path, json.dumps(body).encode(),
                                     {"Content-Type": "application/json"})
        with urllib.request.urlopen(req) as r:
            return json.loads(r.read())

    def test_state_and_module(self):
        state = self.get("/api/state")
        ids = [m["id"] for g in state["groups"] for m in g["modules"]]
        self.assertEqual(sorted(ids), sorted(m.id for m in mods.MODULES))
        mod = self.get("/api/module?id=outlier")
        self.assertIn("outlier", mod["config"])
        self.assertIn("outlier.detection.method", mod["hints"])

    def test_state_picks_up_new_build_without_restart(self):
        self.assertFalse(self.get("/api/state")["groups"][0]["modules"][0]["binary_found"])
        exe = os.path.join(self.tmp, "build", "apps", "loki_outlier",
                           "loki_outlier" + (".exe" if sys.platform.startswith("win") else ""))
        os.makedirs(os.path.dirname(exe), exist_ok=True)
        open(exe, "w").close()
        try:
            self.assertTrue(self.get("/api/state")["groups"][0]["modules"][0]["binary_found"])
        finally:
            shutil.rmtree(os.path.join(self.tmp, "build"))

    def test_save_and_load(self):
        r = self.post("/api/save", {"module": "outlier", "name": "t1", "config": {"a": 1}})
        self.assertIn("t1", r["saved"])
        self.assertEqual(self.get("/api/saved?id=outlier&name=t1")["config"], {"a": 1})

    def test_bad_name_and_outside_output_are_refused(self):
        with self.assertRaises(urllib.error.HTTPError) as e:
            self.post("/api/save", {"module": "outlier", "name": "../x", "config": {}})
        self.assertEqual(e.exception.code, 400)
        with self.assertRaises(urllib.error.HTTPError) as e:
            self.get("/api/text?path=" + urllib.request.quote(__file__))
        self.assertEqual(e.exception.code, 403)
        with self.assertRaises(urllib.error.HTTPError) as e:
            self.get("/api/series?path=" + urllib.request.quote(__file__))
        self.assertEqual(e.exception.code, 403)

    def test_project_routes(self):
        base = self.app.settings.base_workspace
        try:
            state = self.post("/api/project/create", {"name": "Srv", "gnss": True})
            self.assertEqual(state["settings"]["project"], "Srv")
            self.assertEqual(self.get("/api/module?id=gnss")["input_dir"],
                             base + "/PROJECTS/Srv/INPUT")
            self.post("/api/save", {"module": "gnss", "name": "a", "config": {}, "project": "Srv"})
            for path, body in (("/api/run", {"module": "gnss", "config": {}}),
                               ("/api/save", {"module": "gnss", "name": "b", "config": {}}),
                               ("/api/folder", {"which": "INPUT"})):
                with self.assertRaises(urllib.error.HTTPError) as e:
                    self.post(path, {**body, "project": ""})     # page of another project
                self.assertEqual(e.exception.code, 409)
            with self.assertRaises(urllib.error.HTTPError) as e:
                self.post("/api/project/open", {"name": "nope"})
            self.assertEqual(e.exception.code, 400)
        finally:
            state = self.post("/api/project/open", {"name": ""})
        self.assertEqual(state["settings"]["workspace"], base)
        self.assertEqual(self.get("/api/module?id=gnss")["saved"], [])

    def test_history_and_series(self):
        ws = self.app.settings.workspace
        csv_dir = os.path.join(ws, "OUTPUT", "CSV")
        os.makedirs(csv_dir, exist_ok=True)
        p = os.path.join(csv_dir, "h_outlier.csv")
        with open(p, "w") as f:
            f.write("mjd;v\n1;2\n")
        r = self.get("/api/history?id=outlier")
        self.assertEqual(r["runs"], [])
        self.assertIn("h_outlier.csv", [c["name"] for c in r["current"]])
        d = self.get("/api/series?path=" + urllib.request.quote(p))
        self.assertEqual(d["columns"], [[1.0], [2.0]])


if __name__ == "__main__":
    unittest.main()
