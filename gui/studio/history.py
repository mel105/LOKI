"""
Run history: CSV outputs of every finished run are copied to
<workspace>/OUTPUT/GUI/runs/<program>_<stamp>/ so that later runs (which
overwrite OUTPUT/CSV) can be compared with earlier ones.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import time
from typing import List

RUNS_SUBDIR = ("OUTPUT", "GUI", "runs")
META_FILE = "run.json"
KEEP_RUNS = 20          # per program; older run folders are deleted
STAMP_FORMAT = "%Y%m%d_%H%M%S"


def runs_dir(workspace: str) -> str:
    return os.path.join(workspace, *RUNS_SUBDIR)


def stamp(t: float) -> str:
    return time.strftime(STAMP_FORMAT, time.localtime(t))


def archive(workspace: str, module_id: str, started: float, status: str,
            csv_files: List[dict], config_path: str) -> str:
    """Copy the run's CSV files into its run folder and prune old folders."""
    base = os.path.splitext(os.path.basename(config_path))[0]
    d = os.path.join(runs_dir(workspace), base)
    os.makedirs(d, exist_ok=True)
    names = []
    for f in csv_files:
        shutil.copy2(f["path"], os.path.join(d, f["name"]))
        names.append(f["name"])
    meta = {"module": module_id, "started": started, "status": status,
            "label": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(started)),
            "config": os.path.basename(config_path), "csv": names}
    with open(os.path.join(d, META_FILE), "w", encoding="utf-8") as fh:
        json.dump(meta, fh, indent=2)
    prune(workspace, module_id)
    return d


def _run_folders(workspace: str, module_id: str) -> List[str]:
    root = runs_dir(workspace)
    if not os.path.isdir(root):
        return []
    pat = re.compile(re.escape(module_id) + r"_\d{8}_\d{6}$")
    return sorted((n for n in os.listdir(root)
                   if pat.match(n) and os.path.isdir(os.path.join(root, n))), reverse=True)


def prune(workspace: str, module_id: str, keep: int = KEEP_RUNS) -> None:
    root = runs_dir(workspace)
    for n in _run_folders(workspace, module_id)[keep:]:
        shutil.rmtree(os.path.join(root, n), ignore_errors=True)
        cfg = os.path.join(root, n + ".json")
        if os.path.isfile(cfg):
            os.remove(cfg)


def listing(workspace: str, module_id: str) -> List[dict]:
    """Archived runs of a program, newest first."""
    root = runs_dir(workspace)
    out = []
    for n in _run_folders(workspace, module_id):
        d = os.path.join(root, n)
        try:
            with open(os.path.join(d, META_FILE), encoding="utf-8") as fh:
                meta = json.load(fh)
        except (OSError, ValueError):
            continue
        meta["id"] = n
        meta["csv"] = [{"name": c, "path": os.path.join(d, c).replace("\\", "/")}
                       for c in meta.get("csv", []) if os.path.isfile(os.path.join(d, c))]
        out.append(meta)
    return out
