"""
Test of the finished package as on a colleague's PC.

    python tools/package/test_package.py build/package/LOKI_Studio_0.7.0_win64.zip [--gnss]

Extracts the zip into a folder with a space in its name, starts LOKI Studio.exe
with a new user profile and only the Windows folders in PATH (no Python, MSYS2,
Git or gnuplot), runs every program on the samples through the HTTP interface
and checks that it ends well and draws plots. --gnss also downloads one day of
the station GOPE and computes PPP.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
from pathlib import Path

START_TIMEOUT_S = 60
RUN_TIMEOUT_S = 600
PORT = 8791
MIN_PLOT_BYTES = 2000     # a plot without axes and text is smaller


class Studio:
    def __init__(self, base: str, plots: Path):
        self.base = base
        self.plots = plots        # receives the plots of all runs
        self.images = Path()      # OUTPUT/IMG of the workspace

    def call(self, path: str, body=None):
        data = None if body is None else json.dumps(body).encode()
        req = urllib.request.Request(self.base + path, data, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=60) as r:
            return json.load(r)

    def wait_start(self) -> dict:
        end = time.time() + START_TIMEOUT_S
        while True:
            try:
                return self.call("/api/state")
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.5)

    def run(self, module: str, config: dict, download: bool = False) -> dict:
        # Studio lists files up to 2 s older than the run: the plots of the previous
        # program would count for this one.
        for old in self.images.glob("*"):
            old.unlink()
        snap = self.call("/api/run", {"module": module, "config": config, "download": download})
        end = time.time() + RUN_TIMEOUT_S
        while snap["status"] in ("starting", "running") and time.time() < end:
            time.sleep(0.3)
            snap = self.call(f"/api/run?id={snap['id']}&from=0")
        for image in self.images.glob("*.png"):
            shutil.copy2(image, self.plots)
        return snap


def check(name: str, snap: dict, plots: bool = True) -> bool:
    images = snap.get("outputs", {}).get("images", [])
    empty = [i["name"] for i in images if i["size"] < MIN_PLOT_BYTES]
    python = [line for line in snap["lines"] if "[LOKI Studio] Python plots" in line]
    python_ok = all("drawn:" in line for line in python) and (bool(python) or name != "homogeneity")
    ok = snap["status"] == "done" and not empty and (bool(images) or not plots) and python_ok
    print(f"{'ok    ' if ok else 'FAILED'} {name:14s} {snap['status']:8s} {snap['elapsed']:6.1f} s "
          f"{len(images):3d} plots  {' '.join(python)}", flush=True)
    if not ok:
        print(f"  error: {snap['error']}  empty plots: {empty}")
        print("\n".join("  | " + line for line in snap["lines"][-40:]), flush=True)
    return ok


def run_all(studio: Studio, gnss: bool, gnss_data: Path | None) -> bool:
    state = studio.wait_start()
    print("settings:", json.dumps(state["settings"], indent=2))
    studio.images = Path(state["settings"]["workspace"]) / "OUTPUT" / "IMG"
    ok = not state["settings"]["problems"]
    for group in state["groups"]:
        for m in group["modules"]:
            if not m["binary_found"]:
                print("FAILED: missing program", m["binary"])
                ok = False
            elif not m["id"].startswith(("gnss", "tropo")):
                config = studio.call(f"/api/module?id={m['id']}")["config"]
                ok = check(m["id"], studio.run(m["id"], config)) and ok
    if gnss:
        config = studio.call("/api/module?id=gnss")["config"]
        # Only the observations and messages are at BKG, whose server often drops connections; the 9-letter name saves
        # reading its lists. The products of CODE need no login.
        config["gnss"]["download"]["station_id"] = "GOPE00CZE"
        config["gnss"]["constellations"] = ["GPS"]
        config["gnss"]["download"]["orbit_products"] = ["COD0MGXFIN"]
        store = Path(state["settings"]["workspace"]) / "INPUT" / "GNSS" / "gnss_data"
        if gnss_data and gnss_data.is_dir():
            shutil.copytree(gnss_data, store, dirs_exist_ok=True)
        ok = check("gnss download", studio.run("gnss", config, True), plots=False) and ok
        ppp = check("gnss PPP", studio.run("gnss", config))
        qc = studio.call("/api/module?id=gnss_qc")["config"]
        for key in ("station", "year", "doy"):
            qc["gnss"][key] = config["gnss"][key]
        qc["gnss"]["download"]["orbit_products"] = config["gnss"]["download"]["orbit_products"]
        ok = check("gnss_qc", studio.run("gnss_qc", qc)) and ok
        tropo = studio.call("/api/module?id=tropo")["config"]
        for key in ("station", "year", "doy", "constellations", "download"):
            tropo["gnss"][key] = config["gnss"][key]
        ok = check("tropo", studio.run("tropo", tropo)) and ok
        iono = studio.call("/api/module?id=iono")["config"]
        # Empty paths: the files of the station and day, not the sample.
        iono["gnss"].update({key: config["gnss"][key] for key in ("station", "year", "doy")}, obs_file="", nav_file="")
        iono["gnss"]["ppp"]["osb_file"] = ""
        iono["gnss"]["download"]["station_id"] = config["gnss"]["download"]["station_id"]
        iono["iono"]["ionex_files"] = []
        ok = check("iono download", studio.run("iono", iono, True), plots=False) and ok
        ok = check("iono", studio.run("iono", iono)) and ok
        # Also after a failure: the next test asks only for what is still missing.
        if gnss_data and store.is_dir():
            shutil.copytree(store, gnss_data, dirs_exist_ok=True)
        ok = ppp and ok
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("zip", type=Path)
    ap.add_argument("--gnss", action="store_true")
    ap.add_argument("--gnss-data", type=Path,
                    help="folder that keeps the GNSS files, so the next test needs no download")
    ap.add_argument("--plots", type=Path, help="keep the plots in this folder")
    args = ap.parse_args()

    if args.plots:
        args.plots.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="loki package ", ignore_cleanup_errors=True) as tmp:
        with zipfile.ZipFile(args.zip) as z:
            z.extractall(tmp)
        app = Path(tmp) / "LOKI_Studio"
        profile = Path(tmp) / "Test User"
        temp = profile / "Temp"
        temp.mkdir(parents=True)
        plots = args.plots or Path(tmp) / "plots"
        plots.mkdir(exist_ok=True)
        (app / "loki_studio.local.json").write_text(
            json.dumps({"server": {"port": PORT, "open_browser": False}}), encoding="utf-8")
        windows = os.environ["SystemRoot"]
        env = {"SystemRoot": windows, "SystemDrive": os.environ["SystemDrive"],
               "ComSpec": rf"{windows}\System32\cmd.exe", "PATH": rf"{windows}\System32;{windows}",
               "PATHEXT": ".COM;.EXE;.BAT;.CMD", "USERPROFILE": str(profile),
               "LOCALAPPDATA": str(profile), "APPDATA": str(profile),
               "TEMP": str(temp), "TMP": str(temp)}
        proc = subprocess.Popen([str(app / "LOKI Studio.exe")], cwd=tmp, env=env)
        studio = Studio(f"http://127.0.0.1:{PORT}", plots)
        try:
            ok = run_all(studio, args.gnss, args.gnss_data)
            studio.call("/api/quit", {})
            proc.wait(20)
        finally:
            if proc.poll() is None:
                proc.kill()
    print("PACKAGE OK" if ok else "PACKAGE FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
