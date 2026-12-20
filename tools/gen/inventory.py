"""The decomp's modules, code ranges, functions and registered units."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from . import decomp

FUNCTION_RE = re.compile(
    r"^(\S+) kind:function\((arm|thumb),size=0x([0-9a-f]+)\) addr:0x([0-9a-f]+)")
CODE_RANGE_RE = re.compile(r"start:0x([0-9a-f]+) end:0x([0-9a-f]+) kind:code\b")
CONFIG = Path("config/bk9e/arm9")


@dataclass
class Function:
    module: str
    name: str
    address: int
    size: int
    mode: str


@dataclass
class Unit:
    module: str
    symbol: str
    source: str
    kind: str  # "c", "asm" or "data"


@dataclass
class Module:
    name: str
    code_ranges: list[tuple[int, int]]
    functions: dict[str, Function] = field(default_factory=dict)

    @property
    def code_bytes(self) -> int:
        return sum(b - a for a, b in merge(self.code_ranges))


@dataclass
class Inventory:
    modules: dict[str, Module]
    units: list[Unit]
    commit: str
    root: Path


def merge(ranges) -> list[tuple[int, int]]:
    result: list[tuple[int, int]] = []
    for start, end in sorted(ranges):
        if result and start <= result[-1][1]:
            result[-1] = (result[-1][0], max(end, result[-1][1]))
        else:
            result.append((start, end))
    return result


def _module_dirs(root: Path) -> list[tuple[str, Path]]:
    base = root / CONFIG
    dirs = [("arm9", base)]
    dirs += [(name, base / name) for name in ("itcm", "dtcm") if (base / name).is_dir()]
    overlays = base / "overlays"
    if overlays.is_dir():
        dirs += [(p.name, p) for p in sorted(overlays.iterdir())
                 if p.is_dir() and re.fullmatch(r"ov\d{3}", p.name)]
    return dirs


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8") if path.is_file() else ""


def _load_module(name: str, path: Path) -> Module:
    ranges = [(int(a, 16), int(b, 16))
              for a, b in CODE_RANGE_RE.findall(_read(path / "delinks.txt"))]
    module = Module(name, ranges)
    for line in _read(path / "symbols.txt").splitlines():
        m = FUNCTION_RE.match(line)
        if m and int(m.group(3), 16):
            module.functions[m.group(1)] = Function(
                name, m.group(1), int(m.group(4), 16), int(m.group(3), 16), m.group(2))
    return module


def _json(root: Path, name: str) -> dict:
    path = root / name
    if not path.is_file():
        return {}
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise decomp.ToolError(f"{path}: invalid JSON: {exc}") from exc


def _units(root: Path) -> list[Unit]:
    units = []
    for e in _json(root, "matches.json").get("matches", []):
        if e.get("language") in ("c", "cpp"):
            units.append(Unit(e["module"], e["symbol"], e["source"], "c"))
    for e in _json(root, "asm_matches.json").get("matches", []):
        units.append(Unit(e["module"], e["symbol"], e["source"], "asm"))
    for e in _json(root, "data_matches.json").get("data", []):
        symbol = f"{e['section']}@{int(e['start'], 16):#010x}"
        units.append(Unit(e["module"], symbol, e["source"], "data"))
    return units


def load(path: Path) -> Inventory:
    root = decomp.find(path)
    modules = {name: _load_module(name, d) for name, d in _module_dirs(root)}
    return Inventory(modules, _units(root), decomp.commit(root), root)
