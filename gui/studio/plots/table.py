"""CSV tables written by loki::io::CsvTable: columns of different length, texts."""

from __future__ import annotations

import csv
import os
from typing import Dict, List, Sequence

import numpy as np

from . import series


class Table:
    """Columns of a semicolon CSV by name.

    Cells missing at the end of a column are dropped, so every column keeps its
    own length. A column with one value holds a parameter, see scalar().
    """

    def __init__(self, path: str, required: Sequence[str], program: str):
        self.base = os.path.basename(path)
        with open(path, newline="", encoding="utf-8", errors="replace") as f:
            reader = csv.reader(f, delimiter=";")
            self.names: List[str] = [h.strip() for h in next(reader, [])]
            rows = [row for row in reader if len(row) == len(self.names)]
        missing = [c for c in required if c not in self.names]
        if missing:
            raise ValueError(f"{self.base} is not a {program} CSV, "
                             f"missing columns: {', '.join(missing)}.")
        if not rows:
            raise ValueError(f"{self.base} has no data.")
        self._cells: Dict[str, List[str]] = {}
        for name, column in zip(self.names, zip(*rows)):
            cells = [c.strip() for c in column]
            while cells and not cells[-1]:
                cells.pop()
            self._cells[name] = cells

    def __contains__(self, name: str) -> bool:
        return bool(self._cells.get(name))

    def __getitem__(self, name: str) -> np.ndarray:
        return np.array([series.number(c) for c in self._cells[name]], dtype=float)

    def text(self, name: str) -> List[str]:
        return self._cells[name]

    def label(self, name: str, default: str = "") -> str:
        cells = self._cells.get(name)
        return cells[0] if cells else default

    def scalar(self, name: str) -> float:
        cells = self._cells.get(name)
        return series.number(cells[0]) if cells else float("nan")

    def numbered(self, prefix: str) -> List[np.ndarray]:
        """Columns prefix1, prefix2, ... in this order."""
        out = []
        while f"{prefix}{len(out) + 1}" in self:
            out.append(self[f"{prefix}{len(out) + 1}"])
        return out


def sibling(path: str, suffix: str, other: str) -> str:
    """Path of another table of the same run, "" if it was not written."""
    stem, ext = os.path.splitext(path)
    if not stem.endswith(suffix):
        return ""
    p = stem[:len(stem) - len(suffix)] + other + ext
    return p if os.path.isfile(p) else ""
