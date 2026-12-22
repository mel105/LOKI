"""
Output files of a run and safe access to the workspace.

LOKI writes into <workspace>/OUTPUT/{IMG,PROTOCOLS,CSV,LOG}. A run's outputs
are the files there modified after the run started.
"""

from __future__ import annotations

import csv
import datetime
import gzip
import math
import os
import zlib
from typing import Dict, List, Optional

OUTPUT_KINDS = {"IMG": "images", "PROTOCOLS": "protocols", "CSV": "csv", "LOG": "logs"}
IMAGE_EXT = (".png", ".svg")
TIME_SLACK_S = 2.0      # file systems with coarse mtime (FAT, network shares)
MAX_TEXT_BYTES = 4_000_000
MAX_CSV_ROWS = 2000
MAX_PREVIEW_LINES = 60
MAX_SERIES_ROWS = 500_000
MAX_RINEX_HEADER_LINES = 2000


def collect(workspace: str, since: float) -> Dict[str, List[dict]]:
    out: Dict[str, List[dict]] = {v: [] for v in OUTPUT_KINDS.values()}
    for sub, kind in OUTPUT_KINDS.items():
        d = os.path.join(workspace, "OUTPUT", sub)
        if not os.path.isdir(d):
            continue
        for name in sorted(os.listdir(d)):
            p = os.path.join(d, name)
            if not os.path.isfile(p) or name.startswith(".tmp_"):
                continue
            st = os.stat(p)
            if st.st_mtime + TIME_SLACK_S < since:
                continue
            if kind == "images" and not name.lower().endswith(IMAGE_EXT):
                continue
            out[kind].append({"name": name, "path": p.replace("\\", "/"), "size": st.st_size})
    return out


def inside(path: str, root: str) -> bool:
    """True if path lies inside root (after resolving .. and symlinks)."""
    p = os.path.realpath(path)
    r = os.path.realpath(root)
    try:
        return os.path.commonpath([p, r]) == r
    except ValueError:      # different drives on Windows
        return False


def read_text(path: str) -> str:
    with open(path, "rb") as f:
        data = f.read(MAX_TEXT_BYTES)
    return data.decode("utf-8", errors="replace")


def read_csv(path: str, delimiter: str = ";") -> dict:
    rows: List[List[str]] = []
    truncated = False
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        for i, row in enumerate(csv.reader(f, delimiter=delimiter)):
            if i > MAX_CSV_ROWS:
                truncated = True
                break
            rows.append(row)
    return {"header": rows[0] if rows else [], "rows": rows[1:], "truncated": truncated}


def _num(cell: str) -> Optional[float]:
    try:
        v = float(cell)
    except ValueError:
        return None
    return v if math.isfinite(v) else None


def read_series(path: str, delimiter: str = ";") -> dict:
    """Numeric columns of a LOKI CSV for charting; non-numeric cells become None.

    A column is numeric when at least one of its cells parses as a number.
    """
    header: List[str] = []
    cols: List[List[Optional[float]]] = []
    truncated = False
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        for i, row in enumerate(csv.reader(f, delimiter=delimiter)):
            if i == 0:
                header = [h.strip() for h in row]
                cols = [[] for _ in header]
                continue
            if i > MAX_SERIES_ROWS:
                truncated = True
                break
            for j, c in enumerate(cols):
                c.append(_num(row[j]) if j < len(row) else None)
    numeric = [any(v is not None for v in c) for c in cols]
    return {"header": header, "numeric": numeric,
            "columns": [c if n else [] for c, n in zip(cols, numeric)],
            "rows": len(cols[0]) if cols else 0, "truncated": truncated}


def _open_text(path: str):
    if path.lower().endswith(".gz"):
        return gzip.open(path, "rt", encoding="utf-8", errors="replace")
    return open(path, encoding="utf-8", errors="replace")


def _header_time(line: str) -> datetime.datetime:
    y, mo, d, h, mi, s = line[:43].split()[:6]
    return (datetime.datetime(int(y), int(mo), int(d), int(h), int(mi))
            + datetime.timedelta(seconds=float(s)))


def rinex_obs_span(path: str) -> dict:
    """First and last observation time (ISO, GPS time) from a RINEX OBS header.

    Works for .gz and Hatanaka files too: they keep the header as plain text.
    "start" is None when the file is not RINEX OBS or its header has no date,
    "end" is None when the header lacks the optional last observation time.
    """
    span: dict = {"start": None, "end": None}
    try:
        with _open_text(path) as f:
            for i, line in enumerate(f):
                label = line[60:].strip()
                if i >= MAX_RINEX_HEADER_LINES or label == "END OF HEADER":
                    break
                if i == 0 and label not in ("RINEX VERSION / TYPE", "CRINEX VERS   / TYPE"):
                    break
                if label == "TIME OF FIRST OBS":
                    span["start"] = _header_time(line).isoformat()
                elif label == "TIME OF LAST OBS":
                    span["end"] = _header_time(line).isoformat()
    except (OSError, EOFError, ValueError, zlib.error):
        pass
    return span if span["start"] else {"start": None, "end": None}


def preview(path: str) -> dict:
    if not os.path.isfile(path):
        raise FileNotFoundError(f"File not found: {path}")
    lines: List[str] = []
    with _open_text(path) as f:
        for i, line in enumerate(f):
            if i >= MAX_PREVIEW_LINES:
                break
            lines.append(line.rstrip("\r\n"))
    return {"path": path.replace("\\", "/"), "lines": lines, "size": os.path.getsize(path),
            "obs": rinex_obs_span(path)}


def list_dir(path: str, rinex: bool = False) -> dict:
    """Directories and files of path; rinex adds the time span of RINEX OBS files."""
    dirs, files = [], []
    for name in sorted(os.listdir(path), key=str.lower):
        if name.startswith("."):
            continue
        p = os.path.join(path, name)
        if os.path.isdir(p):
            dirs.append(name)
        elif os.path.isfile(p):
            f = {"name": name, "size": os.path.getsize(p)}
            if rinex:
                f["obs"] = rinex_obs_span(p)
            files.append(f)
    parent = os.path.dirname(os.path.abspath(path))
    return {"path": os.path.abspath(path).replace("\\", "/"),
            "parent": parent.replace("\\", "/"), "dirs": dirs, "files": files}
