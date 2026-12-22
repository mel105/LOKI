"""
Projects: one directory per project, each a complete LOKI workspace.

    <projects_dir>/
        active_project.json         which project LOKI Studio has open
        <name>/
            project.json            name, description, date of creation
            INPUT/  OUTPUT/  CONFIG/

The LOKI programs know nothing about projects: they get the project directory
in LOKI_WORKSPACE. The default workspace stays available as the project "".
"""

from __future__ import annotations

import json
import os
import re
import shutil
import time
from typing import List, Optional

from .settings import (ACTIVE_FILE, Settings, is_project_dir, norm, project_path)

META_FILE = "project.json"
OUTPUT_DIRS = ("IMG", "PROTOCOLS", "CSV", "LOG")
GNSS_DATA_DIR = "INPUT/GNSS/gnss_data"
# Layout expected by GnssProductCatalog, plus a place for the user's own RINEX files.
GNSS_DIRS = tuple(f"{GNSS_DATA_DIR}/{d}" for d in
                  ("obs", "nav", "sp3", "clk", "bias", "antex")) + ("INPUT/GNSS/campaign",)
ANTEX_FILE = "antex/igs20.atx"

# ASCII without spaces: the name becomes part of paths handed to gnuplot and CRX2RNX.
NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_-]{0,39}$")
WINDOWS_RESERVED = re.compile(r"^(con|prn|aux|nul|com\d|lpt\d)$", re.IGNORECASE)


def _read_meta(path: str) -> dict:
    try:
        with open(os.path.join(path, META_FILE), encoding="utf-8") as f:
            meta = json.load(f)
        return meta if isinstance(meta, dict) else {}
    except (OSError, ValueError):
        return {}


def names(s: Settings) -> List[str]:
    if not os.path.isdir(s.projects_dir):
        return []
    return sorted((n for n in os.listdir(s.projects_dir)
                   if NAME_RE.match(n) and is_project_dir(project_path(s.projects_dir, n))),
                  key=str.lower)


def listing(s: Settings) -> List[dict]:
    """The default workspace (name "") followed by all projects."""
    out = [{"name": "", "path": s.base_workspace, "description": "", "created": ""}]
    for n in names(s):
        path = project_path(s.projects_dir, n)
        meta = _read_meta(path)
        out.append({"name": n, "path": path,
                    "description": str(meta.get("description", "")),
                    "created": str(meta.get("created", ""))})
    return out


def create(s: Settings, name: str, description: str = "", gnss: bool = False) -> str:
    """Create the directory tree of a new project; returns its path."""
    if not NAME_RE.match(name) or WINDOWS_RESERVED.match(name):
        raise ValueError("Project name: 1 to 40 letters without accents, digits, '_' or '-', "
                         "starting with a letter or digit.")
    # Compared without case, so that the projects can be moved to a Windows disk.
    taken = os.listdir(s.projects_dir) if os.path.isdir(s.projects_dir) else []
    if name.lower() in (n.lower() for n in taken):
        raise ValueError(f"'{name}' already exists in {s.projects_dir}.")
    path = project_path(s.projects_dir, name)
    dirs = ["INPUT", "CONFIG", *(f"OUTPUT/{d}" for d in OUTPUT_DIRS)]
    if gnss:
        dirs += GNSS_DIRS
    for d in dirs:
        os.makedirs(os.path.join(path, d), exist_ok=True)
    meta = {"name": name, "description": description.strip(),
            "created": time.strftime("%Y-%m-%d %H:%M:%S")}
    with open(os.path.join(path, META_FILE), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=4, ensure_ascii=False)
    return path


def activate(s: Settings, name: str) -> None:
    """Remember the project to open; takes effect when the settings are reloaded."""
    if name and name not in names(s):
        raise ValueError(f"Project '{name}' does not exist.")
    os.makedirs(s.projects_dir, exist_ok=True)
    with open(os.path.join(s.projects_dir, ACTIVE_FILE), "w", encoding="utf-8") as f:
        json.dump({"active": name}, f)


# ---- antenna model shared by the projects ------------------------------------


def _needs_antex(gnss: dict) -> bool:
    ppp = gnss.get("ppp") or {}
    products = (gnss.get("download") or {}).get("products") or []
    if ppp.get("antex_file"):
        return False
    return bool(ppp.get("enabled")) or gnss.get("task") in ("ppp", "kinematic_ppp") or "antex" in products


def share_antex(s: Settings, config: dict) -> Optional[str]:
    """Give the open project igs20.atx (about 60 MB) from another project.

    A hard link takes no disk space, and deleting one project leaves the file
    in the others. Where links are not possible (other disk, FAT) it is copied.
    Returns a line for the log, or None when there was nothing to do.
    """
    gnss = config.get("gnss") or {}
    data_dir = (gnss.get("download") or {}).get("data_dir") or GNSS_DATA_DIR
    if not _needs_antex(gnss) or os.path.isabs(data_dir):
        return None
    dest = os.path.join(s.workspace, data_dir, ANTEX_FILE)
    if os.path.isfile(dest):
        return None

    found = []
    for p in listing(s):
        f = os.path.join(p["path"], data_dir, ANTEX_FILE)
        if os.path.isfile(f) and os.path.getsize(f) > 0:
            found.append(f)
    if not found:
        return None
    src = max(found, key=os.path.getmtime)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    try:
        os.link(src, dest)
        how = "linked, no extra disk space"
    except OSError:
        part = dest + ".part"
        shutil.copy2(src, part)
        os.replace(part, dest)
        how = "copied"
    return f"igs20.atx taken from {norm(src)} ({how})"
