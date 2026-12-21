"""Check the data units' pointers against the ROM's relocations.

A data unit's word is a pointer on the DS only when the DS relocation table
(`config/.../relocs.txt`) has an entry at its address. Natively, every pointer in a
data unit's initialiser is an ELF relocation of its object. So each relocation in a
linked data object should sit at a DS address with a relocation; one that does not
is a number the decomp (or the port's redirect) turned into an address:

- a symbol named for a word that is really data (`(void *)data_ov015_02080202` in
  the sine table, boot log stop 89), which the link makes a host address;
- a redirected word (`KHR_HW_U(0x04000002)`, a pair of halfwords in NNS G2D's BG
  size table) that only looks like a hardware address.

Real register tables (fixed I/O addresses, which the DS never relocates) also show:
`khr_hw_io` targets in a table of register addresses are expected.

    python3 -m tools.gen datarelocs --objects build/linux/link/game_objects.txt

needs `readelf` (binutils). Prints one line per suspect relocation.
"""

from __future__ import annotations

import re
import subprocess
from dataclasses import dataclass
from pathlib import Path

from . import link

SECTION_RE = re.compile(r"\s*\[\s*(\d+)\]\s+(\S+)")
RELSEC_RE = re.compile(r"Relocation section '\.rel(\.\S+)'")
NAME_ADDR_RE = re.compile(r"_([0-9a-f]{8})$")
MODULE_RE = re.compile(r"src/([a-z0-9]+)/data/")


@dataclass
class Suspect:
    module: str
    obj: str
    symbol: str
    address: int
    target: str


def _readelf(flag: str, obj: str) -> str:
    return subprocess.run(["readelf", "-W", flag, obj], capture_output=True, text=True,
                          check=True).stdout


def object_relocations(obj: str) -> list[tuple[str, int, str]]:
    """(data symbol, offset in it, relocation target) for each non-debug relocation."""
    index = {}
    for line in _readelf("-S", obj).splitlines():
        m = SECTION_RE.match(line)
        if m:
            index[m.group(2)] = m.group(1)
    symbols: dict[str, list[tuple[int, int, str]]] = {}
    for line in _readelf("-s", obj).splitlines():
        p = line.split()
        if len(p) >= 8 and p[3] == "OBJECT" and p[6] not in ("UND", "COM", "ABS"):
            symbols.setdefault(p[6], []).append((int(p[1], 16), int(p[2]), p[7]))
    out = []
    current = None
    for line in _readelf("-r", obj).splitlines():
        m = RELSEC_RE.match(line)
        if m:
            name = m.group(1)
            current = None if name.startswith((".debug", ".eh_frame")) else index.get(name)
            continue
        p = line.split()
        if current is None or len(p) < 5 or not re.fullmatch(r"[0-9a-f]{8}", p[0]):
            continue
        offset = int(p[0], 16)
        for value, size, name in symbols.get(current, []):
            if value <= offset < value + max(size, 1):
                out.append((name, offset - value, p[4]))
                break
    return out


def check(root: Path, objects: list[str]) -> tuple[int, list[Suspect]]:
    modules = link.load_modules(root)
    checked, suspects = 0, []
    for obj in objects:
        m = MODULE_RE.search(obj)
        if not m or m.group(1) not in modules:
            continue
        module = modules[m.group(1)]
        by_name = {s.name: s.address for s in module.symbols.values()}
        for name, offset, target in object_relocations(obj):
            base = by_name.get(name)
            if base is None:
                found = NAME_ADDR_RE.search(name)
                if not found:
                    continue
                base = int(found.group(1), 16)
            checked += 1
            if base + offset not in module.relocs:
                suspects.append(Suspect(m.group(1), Path(obj).name, name, base + offset, target))
    return checked, suspects
