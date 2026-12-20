"""The translation units the native build compiles: C functions and data."""

from __future__ import annotations

import json
from collections import defaultdict
from dataclasses import asdict, dataclass, field
from pathlib import Path, PurePosixPath

from .inventory import Inventory

# asm units are left out: they need HAL C replacements in a later plan
KINDS = ("c", "data")


@dataclass
class UnitList:
    sources: dict[str, list[str]]
    problems: list[str] = field(default_factory=list)
    commit: str = ""

    def all_sources(self) -> list[str]:
        return sorted({s for paths in self.sources.values() for s in paths})


def build_list(inv: Inventory) -> UnitList:
    per_module: dict[str, set[str]] = defaultdict(set)
    owners: dict[str, set[str]] = defaultdict(set)
    problems = []
    for unit in inv.units:
        if unit.kind not in KINDS:
            continue
        path = PurePosixPath(unit.source)
        if path.is_absolute() or ".." in path.parts or path.parts[:1] != ("src",):
            problems.append(f"{unit.module}:{unit.symbol}: source outside src/: {unit.source}")
            continue
        if not (inv.root / path).is_file():
            problems.append(f"{unit.module}:{unit.symbol}: source does not exist: {unit.source}")
            continue
        per_module[unit.module].add(unit.source)
        owners[unit.source].add(unit.module)
    for source, modules in sorted(owners.items()):
        if len(modules) > 1:
            problems.append(f"source registered for modules {', '.join(sorted(modules))}: {source}")
    sources = {m: sorted(paths) for m, paths in sorted(per_module.items())}
    return UnitList(sources, problems, inv.commit)


def write(result: UnitList, out_dir: Path) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    path = out_dir / "units.json"
    path.write_text(json.dumps(asdict(result), indent=1) + "\n", encoding="utf-8")
    return path
