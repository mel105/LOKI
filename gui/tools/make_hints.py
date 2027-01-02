"""
Generate LOKI Studio field hints from config/CONFIG_REFERENCE.md.

For every program it reads the documentation section of that program, takes
the key tables (help text) and the "<key> options" tables (drop-down values),
maps them to the keys of config/<program>.json and writes
gui/studio/hints/auto/<program>.json.

An option is kept only if the same string literal occurs in the C++ sources
(libs/ and apps/), so the drop-downs never offer a value the parser rejects.
Values that the documentation lists but the code does not know, and config
defaults that are not valid options, are printed as a report.

    python gui/tools/make_hints.py            (writes the files, prints the report)
    python gui/tools/make_hints.py --check    (exit 1 if the files are out of date)
"""

from __future__ import annotations

import json
import os
import re
import sys
from typing import Dict, List, Optional, Set, Tuple

GUI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(GUI)
sys.path.insert(0, GUI)

from studio import modules as mods  # noqa: E402

DOC = os.path.join(ROOT, "config", "CONFIG_REFERENCE.md")
OUT_DIR = os.path.join(GUI, "studio", "hints", "auto")

# Section number of each program in CONFIG_REFERENCE.md.
SECTION = {
    "outlier": 5, "homogeneity": 6, "filter": 7, "regression": 8, "stationarity": 9,
    "arima": 10, "ssa": 11, "decomposition": 12, "spectral": 13, "kalman": 14, "qc": 15,
    "clustering": 16, "simulate": 17, "evt": 18, "kriging": 19, "spline": 20,
    "spatial": 21, "geodesy": 22, "multivariate": 23, "gnss": 24,
    "transform": 25, "helmert": 26, "network": 27, "deformation": 28, "sky": 29, "orbit": 30,
    "gnss_qc": 31, "tropo": 32, "iono": 33,
}
COMMON_SECTIONS = {1: "input", 2: "output", 3: "plots", 4: "stats"}

HEADING_RE = re.compile(r"^\s*(#{2,4})\s+(\d+)(?:\.(\d+))*\.?\s*(.*)$")
OPTIONS_HEAD_RE = re.compile(
    r"^\s*#{3,4}\s+`?([A-Za-z_][\w.]*)`?\s+options\b\s*(?:\(([^)]*)\))?", re.I)
TICK_RE = re.compile(r"`([^`]*)`")
DOTTED_RE = re.compile(r"\b([a-z_]+(?:\.[a-z_]+)+)\b")
MAX_HELP = 400


def cells(line: str) -> List[str]:
    """Split a Markdown table row; '|' inside backticks (e.g. `|z|`) is text."""
    out, cur, code = [], "", False
    for ch in line.strip().strip("|"):
        if ch == "`":
            code = not code
        if ch == "|" and not code:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    out.append(cur.strip())
    return out


def ticks(text: str) -> List[str]:
    return TICK_RE.findall(text)


def cpp_literals() -> Set[str]:
    lits: Set[str] = set()
    for top in ("libs", "apps"):
        for d, _, files in os.walk(os.path.join(ROOT, top)):
            for f in files:
                if f.endswith((".cpp", ".hpp")):
                    with open(os.path.join(d, f), encoding="utf-8", errors="replace") as fh:
                        lits.update(re.findall(r'"([A-Za-z0-9_+\-.]*)"', fh.read()))
    return lits


class Row:
    """One documented key: full dotted path guess, help text and options."""

    def __init__(self, key: str, prefix: str, help_text: str, typ: str):
        self.key = key
        self.prefix = prefix
        self.help = help_text
        self.type = typ
        self.options: List[str] = []

    @property
    def leaf(self) -> str:
        return self.key.split(".")[-1]

    @property
    def full(self) -> str:
        if self.prefix and not self.key.startswith(self.prefix + "."):
            return self.prefix + "." + self.key
        return self.key


def join_overlap(a: str, b: str) -> str:
    """'stationarity.tests' + 'tests.adf' -> 'stationarity.tests.adf'."""
    pa, pb = a.split("."), b.split(".")
    for n in range(min(len(pa), len(pb)), 0, -1):
        if pa[-n:] == pb[:n]:
            return ".".join(pa + pb[n:])
    return a + "." + b


def parse_doc() -> Dict[int, List[Row]]:
    with open(DOC, encoding="utf-8") as f:
        lines = f.read().splitlines()
    rows: Dict[int, List[Row]] = {}
    section = 0
    prefix = ""
    header: Optional[List[str]] = None
    pending_options: Optional[str] = None
    qualifier: List[str] = []
    section_prefix = ""
    in_code = False
    for line in lines:
        if line.strip().startswith("```"):
            in_code = not in_code
            continue
        if in_code:
            continue
        om = OPTIONS_HEAD_RE.match(line)
        if om:
            pending_options = om.group(1)
            qualifier = [t for t in re.split(r"[^a-z0-9_]+", (om.group(2) or "").lower())
                         if t and t not in ("and", "or")]
            header = None
            continue
        m = HEADING_RE.match(line)
        if m:
            section = int(m.group(2))
            d = DOTTED_RE.search(m.group(4))
            prefix = d.group(1) if d else (prefix if m.group(1) == "####" else "")
            section_prefix = prefix
            pending_options = None
            header = None
            continue
        if re.match(r"^\s*#{2,4}\s", line):
            # Unnumbered sub-heading such as "#### ADF test (`tests.adf`)".
            d = DOTTED_RE.search(line)
            if d and section_prefix:
                prefix = join_overlap(section_prefix, d.group(1))
            pending_options = None
            header = None
            continue
        if not line.strip().startswith("|"):
            header = None
            continue
        c = cells(line)
        if header is None:
            header = [h.lower() for h in c]
            continue
        if set(line.replace("|", "").strip()) <= set("-: "):
            continue
        first = ticks(c[0])
        if not first:
            continue
        sect_rows = rows.setdefault(section, [])
        if header[0] in ("key", "flag", "parameter"):
            desc = c[-1]
            typ = c[1] if len(c) > 1 and header[1] == "type" else ""
            for k in first:
                sect_rows.append(Row(k, prefix, desc, typ))
        elif header[0] == "value" and pending_options:
            leaf = pending_options.split(".")[-1]
            cand = [r for r in sect_rows if r.leaf == leaf]
            if qualifier:
                # "trend_type options (ADF and PP)" belongs to adf.* and pp.* rows only.
                targets = [r for r in cand
                           if any(q in r.full.lower().split(".") for q in qualifier)]
            else:
                targets = cand[-1:]
            for r in targets:
                for v in first:
                    if v not in r.options:
                        r.options.append(v)
    return rows


def config_paths(node, path=()) -> List[Tuple[str, object]]:
    out = []
    if isinstance(node, dict):
        for k, v in node.items():
            out += config_paths(v, path + (k,))
    else:
        out.append((".".join(path), node))
    return out


def match(path: str, rows: List[Row]) -> Optional[Row]:
    for r in rows:
        if r.full == path:
            return r
    best, best_len = None, 0
    for r in rows:
        if path.endswith("." + r.full) or path == r.full:
            n = r.full.count(".") + 1
            if n > best_len:
                best, best_len = r, n
    if best:
        return best
    for r in rows:
        if path.endswith("." + r.key):
            return r
    leaf = path.split(".")[-1]
    cand = [r for r in rows if r.leaf == leaf]
    if len({r.full for r in cand}) == 1:
        return cand[0]
    return None


def clean_help(text: str) -> str:
    text = re.sub(r"\*\*|`", "", text)
    text = re.sub(r"\s*See (the )?options (below|table)\.?", "", text, flags=re.I).strip()
    return text if len(text) <= MAX_HELP else text[: MAX_HELP - 3] + "..."


def inline_options(r: Row, lits: Set[str], keys: Set[str]) -> List[str]:
    if "string" not in r.type.lower():
        return []
    vals = [t for t in ticks(r.help) if re.fullmatch(r"[A-Za-z0-9_+\-.]+", t)]
    vals = [v for v in vals if v in lits and v not in keys and not re.fullmatch(r"[\d.]+", v)]
    return vals if len(vals) >= 2 else []


def build(lits: Set[str]) -> Tuple[Dict[str, dict], List[str]]:
    rows = parse_doc()
    common: List[Row] = []
    for sec, name in COMMON_SECTIONS.items():
        for r in rows.get(sec, []):
            r.prefix = r.prefix or name
            common.append(r)
    report: List[str] = []
    out: Dict[str, dict] = {}
    for m in mods.MODULES:
        with open(os.path.join(ROOT, "config", m.config), encoding="utf-8") as f:
            cfg = json.load(f)
        keys = {p.split(".")[-1] for p, _ in config_paths(cfg)}
        own = rows.get(SECTION[m.id], [])
        hints: Dict[str, dict] = {}
        for path, val in config_paths(cfg):
            r = match(path, own) or (match(path, common) if path.split(".")[0]
                                     in COMMON_SECTIONS.values() else None)
            if r is None:
                continue
            h: dict = {}
            if r.help:
                h["help"] = clean_help(r.help)
            opts = r.options
            if not opts:
                # Backticked words in a description are options only if the default is one.
                inline = inline_options(r, lits, keys)
                opts = inline if val in inline else []
            if isinstance(val, str) and opts:
                good = [o for o in opts if o in lits]
                bad = [o for o in opts if o not in lits]
                for b in bad:
                    report.append(f"{m.id}: {path}: documented option '{b}' not found in C++")
                if good:
                    h["options"] = good
                    if val not in good:
                        report.append(f"{m.id}: {path}: config value '{val}' is not a valid option "
                                      f"({', '.join(good)})")
            if h:
                hints[path] = h
        out[m.id] = hints
    return out, report


def main() -> int:
    check = "--check" in sys.argv
    out, report = build(cpp_literals())
    os.makedirs(OUT_DIR, exist_ok=True)
    stale = []
    for mid, hints in out.items():
        path = os.path.join(OUT_DIR, mid + ".json")
        text = json.dumps(hints, indent=4, ensure_ascii=True) + "\n"
        old = open(path, encoding="utf-8").read() if os.path.isfile(path) else ""
        if old != text:
            stale.append(mid)
            if not check:
                with open(path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(text)
        n_opt = sum(1 for h in hints.values() if "options" in h)
        print(f"{mid:14s} {len(hints):4d} fields with help, {n_opt:3d} with options")
    if report:
        print("\nReport:")
        for line in report:
            print("  " + line)
    if check and stale:
        print("\nOut of date:", ", ".join(stale))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
