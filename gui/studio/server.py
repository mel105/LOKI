"""
Local HTTP server of LOKI Studio (standard library only).

The browser page talks to this process over JSON on 127.0.0.1; nothing leaves
the computer.
"""

from __future__ import annotations

import json
import mimetypes
import os
import re
import subprocess
import threading
import time
import traceback
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Callable, Optional

from . import __version__
from . import history
from . import modules as mods
from . import projects
from . import results
from .runner import Runner
from . import settings as st
from .settings import GUI_DIR, Settings, is_windows

STATIC_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "static")
ICON_FILE = os.path.join(GUI_DIR, "loki_studio.png")
SAVED_SUBDIR = "CONFIG"
OPENABLE_DIRS = ("INPUT", "OUTPUT")
PROBE_TIMEOUT_S = 1.0
QUIT_WAIT_S = 5.0
NAME_RE = re.compile(r"^[A-Za-z0-9_.-]{1,80}$")
MAX_BODY = 8_000_000


class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status


class App:
    """Process state shared by request handlers."""

    def __init__(self, settings: Settings, loader: Callable[[], Settings] = st.load):
        self.settings = settings
        self.loader = loader
        self.runner = Runner(settings)
        self.httpd: Optional[ThreadingHTTPServer] = None

    # ---- saved configurations ------------------------------------------------

    def saved_dir(self, module_id: str) -> str:
        return os.path.join(self.settings.workspace, SAVED_SUBDIR, module_id)

    def saved_list(self, module_id: str) -> list:
        d = self.saved_dir(module_id)
        if not os.path.isdir(d):
            return []
        return sorted(n[:-5] for n in os.listdir(d) if n.endswith(".json"))

    def saved_path(self, module_id: str, name: str) -> str:
        if not NAME_RE.match(name):
            raise ApiError(400, "Name may contain only letters, digits, '_', '-' and '.'.")
        return os.path.join(self.saved_dir(module_id), name + ".json")

    # ---- API -----------------------------------------------------------------

    def reload_settings(self) -> None:
        """Re-read loki_studio(.local).json so new builds or paths need no restart."""
        new = self.loader()
        new.host, new.port = self.settings.host, self.settings.port
        self.settings = new
        self.runner.settings = new

    def state(self) -> dict:
        self.reload_settings()
        return {"version": __version__, "settings": self.settings.summary(),
                "projects": projects.listing(self.settings),
                "groups": mods.catalogue(self.settings)}

    # ---- projects ------------------------------------------------------------

    def open_project(self, name: str) -> dict:
        projects.activate(self.settings, name)
        return self.state()

    def create_project(self, body: dict) -> dict:
        name = str(body.get("name", "")).strip()
        projects.create(self.settings, name, str(body.get("description", "")),
                        bool(body.get("gnss")))
        return self.open_project(name)

    def check_project(self, body: dict) -> None:
        """Refuse work from a page that still shows another project (second browser tab)."""
        if body.get("project", self.settings.project) != self.settings.project:
            now = self.settings.project or "the default workspace"
            raise ApiError(409, f"Another project was opened in the meantime ({now}). "
                                "Go back to All programs and open the project again.")

    def open_folder(self, which: str) -> dict:
        if which not in OPENABLE_DIRS:
            raise ApiError(400, "Unknown folder.")
        path = os.path.join(self.settings.workspace, which)
        os.makedirs(path, exist_ok=True)
        if is_windows():
            os.startfile(os.path.normpath(path))  # type: ignore[attr-defined]
        else:
            subprocess.Popen(["xdg-open", path], stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return {"path": path.replace("\\", "/")}

    def module(self, module_id: str) -> dict:
        m = mods.get(module_id)
        ws = self.settings.workspace
        input_dir = st.norm(os.path.join(ws, "INPUT"))
        start = st.norm(os.path.join(input_dir, m.input_start))
        return {"module": mods.describe(m, self.settings),
                "config": mods.load_default_config(m, self.settings),
                "hints": mods.hints(m),
                "saved": self.saved_list(m.id),
                "project": self.settings.project,
                "input_dir": input_dir,
                "input_base": st.norm(os.path.join(ws, m.input_base)),
                "input_start": start if os.path.isdir(start) else input_dir}

    def load_saved(self, module_id: str, name: str) -> dict:
        p = self.saved_path(mods.get(module_id).id, name)
        if not os.path.isfile(p):
            raise ApiError(404, f"Saved config '{name}' not found.")
        with open(p, encoding="utf-8") as f:
            return {"config": json.load(f)}

    def save(self, body: dict) -> dict:
        self.check_project(body)
        m = mods.get(body.get("module", ""))
        p = self.saved_path(m.id, str(body.get("name", "")))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8") as f:
            json.dump(body["config"], f, indent=4)
        return {"path": p.replace("\\", "/"), "saved": self.saved_list(m.id)}

    def output_path(self, path: str) -> str:
        root = os.path.join(self.settings.workspace, "OUTPUT")
        if not results.inside(path, root) or not os.path.isfile(path):
            raise ApiError(403, "Only files inside <workspace>/OUTPUT can be opened.")
        return path


def make_handler(app: App):
    class Handler(BaseHTTPRequestHandler):
        server_version = "loki_studio/" + __version__

        def log_message(self, fmt, *args):  # quiet console
            pass

        # ---- helpers ---------------------------------------------------------

        def _host_ok(self) -> bool:
            # Blocks DNS-rebinding: only requests addressed to this machine.
            host = (self.headers.get("Host") or "").rsplit(":", 1)[0].strip("[]")
            return host in ("127.0.0.1", "localhost", "::1", app.settings.host)

        def _send(self, status: int, body: bytes, ctype: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _json(self, obj, status: int = 200) -> None:
            self._send(status, json.dumps(obj).encode("utf-8"), "application/json")

        def _file(self, path: str) -> None:
            ctype = mimetypes.guess_type(path)[0] or "application/octet-stream"
            if ctype.startswith("text/"):
                ctype += "; charset=utf-8"
            with open(path, "rb") as f:
                self._send(200, f.read(), ctype)

        def _body(self) -> dict:
            n = int(self.headers.get("Content-Length") or 0)
            if n > MAX_BODY:
                raise ApiError(413, "Request too large.")
            return json.loads(self.rfile.read(n) or b"{}")

        def _dispatch(self, fn) -> None:
            if not self._host_ok():
                self._json({"error": "Forbidden host."}, 403)
                return
            try:
                fn()
            except ApiError as e:
                self._json({"error": str(e)}, e.status)
            except (KeyError, FileNotFoundError, ValueError, RuntimeError, OSError) as e:
                msg = e.args[0] if isinstance(e, KeyError) and e.args else str(e)
                self._json({"error": msg}, 400)
            except Exception as e:  # noqa: BLE001
                traceback.print_exc()
                self._json({"error": f"{type(e).__name__}: {e}"}, 500)

        # ---- routes ----------------------------------------------------------

        def do_GET(self):
            self._dispatch(self._get)

        def do_POST(self):
            self._dispatch(self._post)

        def _get(self):
            u = urllib.parse.urlparse(self.path)
            q = {k: v[-1] for k, v in urllib.parse.parse_qs(u.query).items()}
            path = u.path
            if path in ("/", "/index.html"):
                return self._file(os.path.join(STATIC_DIR, "index.html"))
            if path == "/icon.png":
                return self._file(ICON_FILE)
            if path.startswith("/static/"):
                p = os.path.join(STATIC_DIR, os.path.basename(path))
                if not os.path.isfile(p):
                    raise ApiError(404, "Not found.")
                return self._file(p)
            if path == "/api/state":
                return self._json(app.state())
            if path == "/api/module":
                return self._json(app.module(q.get("id", "")))
            if path == "/api/saved":
                return self._json(app.load_saved(q.get("id", ""), q.get("name", "")))
            if path == "/api/files":
                d = q.get("dir") or os.path.join(app.settings.workspace, "INPUT")
                if not os.path.isdir(d):
                    d = app.settings.workspace
                return self._json(results.list_dir(d, q.get("rinex") == "1"))
            if path == "/api/preview":
                return self._json(results.preview(q.get("path", "")))
            if path == "/api/run":
                run = app.runner.get(q.get("id", ""))
                return self._json(run.snapshot(int(q.get("from", "0"))))
            if path == "/api/output":
                return self._file(app.output_path(q.get("path", "")))
            if path == "/api/text":
                return self._json({"text": results.read_text(app.output_path(q.get("path", "")))})
            if path == "/api/csv":
                return self._json(results.read_csv(app.output_path(q.get("path", ""))))
            if path == "/api/series":
                return self._json(results.read_series(app.output_path(q.get("path", ""))))
            if path == "/api/history":
                m = mods.get(q.get("id", ""))
                ws = app.settings.workspace
                return self._json({"runs": history.listing(ws, m.id),
                                   "current": results.collect(ws, 0)["csv"]})
            raise ApiError(404, "Not found.")

        def _post(self):
            path = urllib.parse.urlparse(self.path).path
            body = self._body()
            if path == "/api/run":
                app.check_project(body)
                run = app.runner.start(body.get("module", ""), body["config"],
                                       bool(body.get("download")))
                return self._json(run.snapshot())
            if path == "/api/stop":
                app.runner.get(body.get("id", "")).stop()
                return self._json({"ok": True})
            if path == "/api/save":
                return self._json(app.save(body))
            if path == "/api/project/create":
                return self._json(app.create_project(body))
            if path == "/api/project/open":
                return self._json(app.open_project(str(body.get("name", ""))))
            if path == "/api/folder":
                app.check_project(body)
                return self._json(app.open_folder(str(body.get("which", ""))))
            if path == "/api/quit":
                self._json({"ok": True})
                threading.Thread(target=app.httpd.shutdown, daemon=True).start()
                return None
            raise ApiError(404, "Not found.")

    return Handler


def _stop_running_instance(host: str, port: int) -> None:
    """Ask an older LOKI Studio on this port to quit, so the new one gets the port.

    Without this a second start silently binds the next port while the browser
    keeps showing the old instance with its old settings.
    """
    base = f"http://{host}:{port}"
    try:
        with urllib.request.urlopen(base + "/api/state", timeout=PROBE_TIMEOUT_S) as r:
            if "groups" not in json.loads(r.read()):
                return
    except (OSError, ValueError, urllib.error.URLError):
        return
    print(f"Stopping the LOKI Studio already running at {base}/ ...")
    req = urllib.request.Request(base + "/api/quit", b"{}", {"Content-Type": "application/json"})
    try:
        urllib.request.urlopen(req, timeout=PROBE_TIMEOUT_S).read()
    except (OSError, urllib.error.URLError):
        pass
    deadline = time.time() + QUIT_WAIT_S
    while time.time() < deadline:
        try:
            urllib.request.urlopen(base + "/api/state", timeout=PROBE_TIMEOUT_S).read()
        except (OSError, urllib.error.URLError):
            return
        time.sleep(0.2)


def serve(settings: Settings) -> None:
    _stop_running_instance(settings.host, settings.port)
    app = App(settings)
    httpd = None
    port = settings.port
    for candidate in range(port, port + 20):    # next free port if taken
        try:
            httpd = ThreadingHTTPServer((settings.host, candidate), make_handler(app))
            port = candidate
            break
        except OSError:
            continue
    if httpd is None:
        raise OSError(f"No free port in {settings.port}..{settings.port + 19}.")
    app.httpd = httpd
    url = f"http://{settings.host}:{port}/"
    print(f"LOKI Studio {__version__} running at {url}  (Ctrl+C to stop)")
    for p in settings.problems:
        print("  WARNING:", p)
    if settings.open_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
