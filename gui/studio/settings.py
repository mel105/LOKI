"""
GUI settings (loki_studio.json) and resolution of the LOKI paths.

Paths that matter:
    loki_root  repository root (config/ lives here)
    build_dir  CMake build directory that contains apps/<program>/<binary>
    workspace  data root with INPUT/ and OUTPUT/ (same meaning as in LOKI configs);
               the directory of the open project, if one is open
    projects_dir  directory with one sub-directory per project
"""

from __future__ import annotations

import json
import os
import shutil
import sys
from dataclasses import dataclass, field
from typing import List, Optional

GUI_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SETTINGS_FILE = os.path.join(GUI_DIR, "loki_studio.json")
# Personal overrides (not committed): same keys as loki_studio.json.
LOCAL_SETTINGS_FILE = os.path.join(GUI_DIR, "loki_studio.local.json")
WORKSPACE_ENV_VAR = "LOKI_WORKSPACE"
PROJECTS_SUBDIR = "PROJECTS"            # default projects_dir inside the workspace
ACTIVE_FILE = "active_project.json"     # in projects_dir: {"active": "<name>"}

# Build directories searched in this order when build_dir is not set.
BUILD_CANDIDATES = ("release", "release-ninja", "debug", "debug-ninja", "rel", "")

DEFAULTS = {
    "server": {"host": "127.0.0.1", "port": 8780, "open_browser": True},
    "loki_root": "",
    "build_dir": "",
    "workspace": "",
    "projects_dir": "",
    "extra_path": [],
}


def is_windows() -> bool:
    return sys.platform.startswith("win")


def norm(path: str) -> str:
    """Absolute path with forward slashes (gnuplot and LOKI expect them on Windows)."""
    return os.path.abspath(path).replace("\\", "/")


def project_path(projects_dir: str, name: str) -> str:
    return norm(os.path.join(projects_dir, name))


def is_project_dir(path: str) -> bool:
    """A project made by LOKI Studio, or a workspace the user copied there by hand."""
    return (os.path.isfile(os.path.join(path, "project.json"))
            or os.path.isdir(os.path.join(path, "INPUT")))


@dataclass
class Settings:
    host: str = "127.0.0.1"
    port: int = 8780
    open_browser: bool = True
    loki_root: str = ""
    build_dir: str = ""
    workspace: str = ""          # workspace of the open project
    base_workspace: str = ""     # workspace from the settings, used without a project
    projects_dir: str = ""
    project: str = ""            # open project, "" = base_workspace
    extra_path: List[str] = field(default_factory=list)
    problems: List[str] = field(default_factory=list)

    def env(self) -> dict:
        """Environment for a LOKI binary: workspace override + extra PATH entries."""
        env = dict(os.environ)
        env[WORKSPACE_ENV_VAR] = self.workspace
        if self.extra_path:
            env["PATH"] = os.pathsep.join(self.extra_path + [env.get("PATH", "")])
        return env

    def summary(self) -> dict:
        return {
            "loki_root": self.loki_root,
            "build_dir": self.build_dir,
            "workspace": self.workspace,
            "projects_dir": self.projects_dir,
            "project": self.project,
            "extra_path": self.extra_path,
            "settings_file": norm(LOCAL_SETTINGS_FILE),
            "problems": self.problems,
        }


def _merge(base: dict, over: dict) -> dict:
    out = dict(base)
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = _merge(out[k], v)
        else:
            out[k] = v
    return out


def _find_build_dir(root: str) -> Optional[str]:
    build = os.path.join(root, "build")
    for name in BUILD_CANDIDATES:
        cand = os.path.join(build, name) if name else build
        if os.path.isdir(os.path.join(cand, "apps")):
            return cand
    if os.path.isdir(build):
        for name in sorted(os.listdir(build)):
            cand = os.path.join(build, name)
            if os.path.isdir(os.path.join(cand, "apps")):
                return cand
    return None


def _default_workspace(root: str) -> str:
    """Same rule the LOKI scripts use: env var first, else 'workspace' of a config
    resolved against the repository root (the configs ship with "..")."""
    env = os.environ.get(WORKSPACE_ENV_VAR, "")
    if env:
        return env
    ref = os.path.join(root, "config", "outlier.json")
    try:
        with open(ref, encoding="utf-8") as f:
            ws = json.load(f).get("workspace", "..")
    except (OSError, ValueError):
        ws = ".."
    return ws if os.path.isabs(ws) else os.path.join(root, ws)


def _active_project(s: Settings) -> str:
    try:
        with open(os.path.join(s.projects_dir, ACTIVE_FILE), encoding="utf-8") as f:
            data = json.load(f)
        name = data.get("active", "") if isinstance(data, dict) else ""
    except (OSError, ValueError):
        return ""
    if not isinstance(name, str) or not name:
        return ""
    if os.path.basename(name) != name or not is_project_dir(project_path(s.projects_dir, name)):
        s.problems.append(f"Project '{name}' was not found in {s.projects_dir}. "
                          "The default workspace is open instead.")
        return ""
    return name


def load(path: str = SETTINGS_FILE, local: str = LOCAL_SETTINGS_FILE) -> Settings:
    raw = DEFAULTS
    for p in (path, local):
        if p and os.path.isfile(p):
            with open(p, encoding="utf-8") as f:
                raw = _merge(raw, json.load(f))

    s = Settings()
    s.host = raw["server"]["host"]
    s.port = int(raw["server"]["port"])
    s.open_browser = bool(raw["server"]["open_browser"])

    root = raw["loki_root"] or os.path.dirname(GUI_DIR)
    s.loki_root = norm(root)
    if not os.path.isdir(os.path.join(s.loki_root, "config")):
        s.problems.append(f"loki_root '{s.loki_root}' has no config/ directory.")

    build = raw["build_dir"]
    if build and not os.path.isabs(build):
        build = os.path.join(s.loki_root, build)
    if not build:
        build = _find_build_dir(s.loki_root) or ""
    s.build_dir = norm(build) if build else ""
    if not s.build_dir or not os.path.isdir(s.build_dir):
        if raw["build_dir"]:
            s.problems.append(f"build_dir '{s.build_dir}' from loki_studio(.local).json "
                              "does not exist.")
        else:
            searched = norm(os.path.join(s.loki_root, "build"))
            s.problems.append(f"No LOKI binaries found in {searched}/<preset>/apps/. Build them "
                              "(./scripts/loki.sh build all release --copy-dlls) or set "
                              "'build_dir' in gui/loki_studio.local.json.")

    ws = raw["workspace"] or _default_workspace(s.loki_root)
    if not os.path.isabs(ws):
        ws = os.path.join(s.loki_root, ws)
    s.base_workspace = norm(ws)
    if not os.path.isdir(s.base_workspace):
        s.problems.append(f"Workspace '{s.base_workspace}' does not exist.")
    s.projects_dir = norm(os.path.join(s.base_workspace, raw["projects_dir"] or PROJECTS_SUBDIR))
    s.project = _active_project(s)
    s.workspace = (project_path(s.projects_dir, s.project) if s.project else s.base_workspace)

    s.extra_path = [norm(p) for p in raw.get("extra_path", []) if p]
    # LOKI draws every plot through a gnuplot pipe; without it runs end with no PNG.
    if shutil.which("gnuplot", path=s.env()["PATH"]) is None:
        s.problems.append("gnuplot not found in PATH - plots will not be created. Install it "
                          "(MSYS2: pacman -S mingw-w64-ucrt-x86_64-gnuplot) and add its folder "
                          "to 'extra_path' in gui/loki_studio.local.json "
                          "(e.g. C:/msys64/ucrt64/bin).")
    return s
