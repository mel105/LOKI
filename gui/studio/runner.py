"""
Running a LOKI binary: write the config, start the process, collect its output.

One run at a time per module is enough for a desktop tool, but the registry
keeps every run of the session so the page can reconnect to it.
"""

from __future__ import annotations

import json
import os
import signal
import subprocess
import sys
import threading
import time
import uuid
from typing import Dict, List, Optional

from . import history
from . import modules as mods
from . import plots
from . import projects
from . import results
from .settings import Settings, is_windows

MAX_LINES = 20000
# After the program exits, wait at most this long for the rest of its output.
# A child it left behind (e.g. gnuplot) can keep the pipe open indefinitely.
READER_GRACE_S = 3.0
DOWNLOAD_MODULES = ("gnss", "gnss_qc", "tropo", "iono")      # programs with a downloader
DOWNLOAD_ARGS = ("--download-only",)


class Run:
    """One execution of a LOKI binary."""

    def __init__(self, module: mods.Module, settings: Settings, config: dict,
                 download: bool = False):
        self.id = uuid.uuid4().hex[:12]
        self.module = module
        self.settings = settings
        self.download = download      # only fetch the input files, no computation
        self.lines: List[str] = []
        self.dropped = 0              # lines removed from the front (MAX_LINES)
        self.status = "starting"      # starting | running | done | failed | stopped
        self.returncode: Optional[int] = None
        self.error = ""
        self.started = time.time()
        self.finished: Optional[float] = None
        self.proc: Optional[subprocess.Popen] = None
        self.stopping = False
        self.lock = threading.Lock()
        self.python_plots: List[str] = []      # images drawn by studio.plots
        self.config = config
        run_config = plots.without_gnuplot(module.id, config)
        self.gnuplot_off = run_config is not config
        self.config_path = self._write_config(run_config)

    def _write_config(self, config: dict) -> str:
        d = history.runs_dir(self.settings.workspace)
        os.makedirs(d, exist_ok=True)
        # A download is not a run to compare later: one file, overwritten each time.
        suffix = "download" if self.download else history.stamp(self.started)
        path = os.path.join(d, f"{self.module.id}_{suffix}.json").replace("\\", "/")
        with open(path, "w", encoding="utf-8") as f:
            json.dump(config, f, indent=4)
        return path

    def _add(self, line: str) -> None:
        with self.lock:
            self.lines.append(line.rstrip("\r\n"))
            if len(self.lines) > MAX_LINES:
                n = len(self.lines) - MAX_LINES
                del self.lines[:n]
                self.dropped += n

    def start(self) -> None:
        exe = mods.binary_path(self.module, self.settings)
        if not os.path.isfile(exe):
            self.status = "failed"
            self.error = f"Binary not found: {exe}"
            self.finished = time.time()
            return
        # Some LOKI writers do not create their output directory themselves.
        for sub in results.OUTPUT_KINDS:
            os.makedirs(os.path.join(self.settings.workspace, "OUTPUT", sub), exist_ok=True)
        flags = subprocess.CREATE_NO_WINDOW if is_windows() else 0
        cmd = [exe, self.config_path, *(DOWNLOAD_ARGS if self.download else ())]
        self._add("$ " + " ".join(cmd))
        self._add(f"  LOKI_WORKSPACE={self.settings.workspace}")
        if self.gnuplot_off:
            self._add("[LOKI Studio] Plots are drawn in Python, gnuplot is off for this program")
        if self.module.id in DOWNLOAD_MODULES:
            try:
                note = projects.share_antex(self.settings, self.config)
            except OSError as exc:
                note = f"Could not take igs20.atx from another project: {exc}"
            if note:
                self._add(f"[LOKI Studio] {note}")
        try:
            self.proc = subprocess.Popen(
                cmd, cwd=self.settings.workspace, env=self.settings.env(),
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, encoding="utf-8", errors="replace", bufsize=1,
                creationflags=flags, start_new_session=not is_windows())
        except OSError as exc:
            self.status = "failed"
            self.error = f"Cannot start {exe}: {exc}"
            self.finished = time.time()
            return
        self.status = "running"
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()
        threading.Thread(target=self._finish, daemon=True).start()

    def _read(self) -> None:
        assert self.proc is not None and self.proc.stdout is not None
        try:
            for line in self.proc.stdout:
                self._add(line)
        except (OSError, ValueError):
            pass                      # pipe closed

    def _finish(self) -> None:
        assert self.proc is not None
        self.returncode = self.proc.wait()
        self.reader.join(READER_GRACE_S)
        status = "stopped" if self.stopping else self.status
        if status != "stopped":
            status = "done" if self.returncode == 0 else "failed"
            if self.returncode != 0:
                self.error = f"{self.module.exe} exited with code {self.returncode}."
        try:
            outs = results.collect(self.settings.workspace, self.started)
            if status == "done" and not self.download:
                self._draw_plots(outs["csv"])
            if not self.download:
                history.archive(self.settings.workspace, self.module.id, self.started,
                                status, outs["csv"], self.config_path)
        except OSError as exc:
            self._add(f"[LOKI Studio] Could not archive CSV outputs: {exc}")
        # Status last: the page stops polling once it sees a final status.
        self.finished = time.time()
        self.status = status

    def _draw_plots(self, csv_files: List[dict]) -> None:
        """Python plots of the CSV files; a failure never affects the run itself."""
        program = self.module.id
        files = [f for f in csv_files if plots.is_input(program, f["name"])]
        if not files:
            return
        problem = plots.missing_packages()
        if problem:
            self._add(f"[LOKI Studio] Python plots skipped: {problem}. To get them, install "
                      f"the packages listed in gui/{plots.REQUIREMENTS} for {sys.executable}")
            return
        section = self.config.get("plots")
        fmt = section.get("output_format") if isinstance(section, dict) else None
        if fmt not in plots.FORMATS:
            fmt = plots.DEFAULT_FORMAT
        out = os.path.join(self.settings.workspace, "OUTPUT", "IMG")
        for f in files:
            try:
                self.python_plots += plots.render(program, f["path"], out, fmt)
            except Exception as exc:  # noqa: BLE001 - drawing must not fail the run
                self._add(f"[LOKI Studio] Python plots of {f['name']} failed: {exc}")
        self._add(f"[LOKI Studio] Python plots drawn: {len(self.python_plots)}")

    def stop(self) -> None:
        if self.proc is not None and self.proc.poll() is None:
            self.stopping = True
            self.error = "Stopped by user."
            self._kill_tree()

    def _kill_tree(self) -> None:
        """Stop the program together with any child it started (gnuplot)."""
        assert self.proc is not None
        try:
            if is_windows():
                subprocess.run(["taskkill", "/T", "/F", "/PID", str(self.proc.pid)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               creationflags=subprocess.CREATE_NO_WINDOW, check=False)
            else:
                os.killpg(self.proc.pid, signal.SIGTERM)
        except OSError:
            pass
        if self.proc.poll() is None:
            self.proc.kill()

    def snapshot(self, start: int = 0) -> dict:
        # start/next count all lines ever written, so trimming keeps the page in step.
        with self.lock:
            lines = self.lines[max(0, start - self.dropped):]
            nxt = self.dropped + len(self.lines)
        out = {
            "id": self.id,
            "module": self.module.id,
            "status": self.status,
            "download": self.download,
            "returncode": self.returncode,
            "error": self.error,
            "config_path": self.config_path,
            "elapsed": round((self.finished or time.time()) - self.started, 1),
            "lines": lines,
            "next": nxt,
        }
        if self.status in ("done", "failed", "stopped"):
            out["outputs"] = results.collect(self.settings.workspace, self.started)
            # Python plots first, in the order they were drawn (overview first).
            order = {os.path.basename(p): i for i, p in enumerate(self.python_plots)}
            out["outputs"]["images"].sort(key=lambda f: order.get(f["name"], len(order)))
        return out


class Runner:
    """Registry of runs of this session."""

    def __init__(self, settings: Settings):
        self.settings = settings
        self.runs: Dict[str, Run] = {}
        self.lock = threading.Lock()

    def start(self, module_id: str, config: dict, download: bool = False) -> Run:
        m = mods.get(module_id)
        if download and m.id not in DOWNLOAD_MODULES:
            raise ValueError(f"{m.title} has nothing to download.")
        with self.lock:
            busy = [r for r in self.runs.values()
                    if r.module.id == m.id and r.status in ("starting", "running")]
            if busy:
                raise RuntimeError(f"{m.title} is already running.")
            run = Run(m, self.settings, config, download)
            self.runs[run.id] = run
        run.start()
        return run

    def get(self, run_id: str) -> Run:
        try:
            return self.runs[run_id]
        except KeyError:
            raise KeyError(f"Unknown run '{run_id}'.") from None
