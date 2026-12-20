"""Code-byte coverage: what the decomp still lacks as C, per module."""

from __future__ import annotations

import json
from collections import defaultdict
from dataclasses import asdict, dataclass, field
from pathlib import Path

from .decomp import ToolError
from .inventory import Inventory, merge

KINDS = ("unmatched", "asm", "unidentified")


@dataclass
class Gap:
    module: str
    start: int
    end: int
    kind: str  # "asm", "unmatched" or "unidentified"
    functions: list[str] = field(default_factory=list)

    @property
    def size(self) -> int:
        return self.end - self.start


@dataclass
class GapReport:
    commit: str
    c_bytes: int
    asm_bytes: int
    gaps: list[Gap]
    code_bytes: int = 0
    # registered units naming a function the inventory does not have
    unknown_units: list[str] = field(default_factory=list)


def _subtract(ranges, spans):
    """Parts of the merged `ranges` not covered by the sorted `spans`."""
    out = []
    for start, end in ranges:
        cursor = start
        for a, b in spans:
            if b <= cursor or a >= end:
                continue
            if a > cursor:
                out.append((cursor, a))
            cursor = max(cursor, b)
        if cursor < end:
            out.append((cursor, end))
    return out


def compute(inv: Inventory) -> GapReport:
    keys = {"c": set(), "asm": set()}
    for unit in inv.units:
        if unit.kind in keys:
            keys[unit.kind].add((unit.module, unit.symbol))
    unknown = []
    for kind in keys.values():
        for m, s in kind:
            if m not in inv.modules or s not in inv.modules[m].functions:
                unknown.append(f"{m}:{s}")
    report = GapReport(inv.commit, 0, 0, [], unknown_units=sorted(set(unknown)))
    for name, module in inv.modules.items():
        ranges = merge(module.code_ranges)
        report.code_bytes += sum(b - a for a, b in ranges)
        pieces: list[Gap] = []
        funcs = sorted(module.functions.values(), key=lambda f: f.address)
        for f in funcs:
            key = (name, f.name)
            if key in keys["c"]:
                report.c_bytes += f.size
                continue
            if key in keys["asm"]:
                report.asm_bytes += f.size
                kind = "asm"
            else:
                kind = "unmatched"
            pieces.append(Gap(name, f.address, f.address + f.size, kind, [f.name]))
        spans = [(f.address, f.address + f.size) for f in funcs]
        pieces += [Gap(name, a, b, "unidentified") for a, b in _subtract(ranges, spans)]
        pieces.sort(key=lambda g: g.start)
        for gap in pieces:
            last = report.gaps[-1] if report.gaps else None
            if last and last.module == name and last.kind == gap.kind and last.end == gap.start:
                last.end = gap.end
                last.functions += gap.functions
            else:
                report.gaps.append(gap)
    return report


def write(report: GapReport, out_dir: Path) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    data = asdict(report)
    for gap in data["gaps"]:
        gap["start"] = f"0x{gap['start']:08x}"
        gap["end"] = f"0x{gap['end']:08x}"
    path = out_dir / "gaps.json"
    path.write_text(json.dumps(data, indent=1) + "\n", encoding="utf-8")
    return path


def read(out_dir: Path, current_commit: str) -> GapReport:
    path = out_dir / "gaps.json"
    if not path.is_file():
        raise ToolError(f"no report at {path}: run gaps")
    data = json.loads(path.read_text(encoding="utf-8"))
    if data["commit"] != current_commit:
        raise ToolError(f"report is for decomp {data['commit']}, "
                        f"current is {current_commit}: rerun gaps")
    gaps = [Gap(g["module"], int(g["start"], 16), int(g["end"], 16), g["kind"], g["functions"])
            for g in data.pop("gaps")]
    return GapReport(gaps=gaps, **data)


def totals(report: GapReport):
    """(per-kind bytes, per-module {kind: bytes}) for the summary."""
    per_kind = dict.fromkeys(KINDS, 0)
    per_module: dict[str, dict[str, int]] = defaultdict(lambda: dict.fromkeys(KINDS, 0))
    for gap in report.gaps:
        per_kind[gap.kind] += gap.size
        per_module[gap.module][gap.kind] += gap.size
    return per_kind, dict(per_module)
