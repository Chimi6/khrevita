"""Fixed DS addresses the game's C uses as pointers."""

from __future__ import annotations

import json
import re
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path

# checked in order: the small regions inside main RAM come before `mainram`
REGIONS = [
    ("itcm", 0x01ff8000, 0x01ffffff),
    ("dtcm", 0x027e0000, 0x027e3fff),
    ("shared", 0x027ff000, 0x027fffff),
    ("shared", 0x02fff000, 0x02ffffff),
    ("mainram", 0x02000000, 0x02ffffff),
    ("io", 0x04000000, 0x04ffffff),
    ("palette", 0x05000000, 0x05ffffff),
    ("vram", 0x06000000, 0x06ffffff),
    ("oam", 0x07000000, 0x07ffffff),
]
REGION_NAMES = ("io", "shared", "palette", "vram", "oam", "mainram", "itcm", "dtcm")

# a cast to a pointer type: identifiers, spaces and at least one `*`, e.g. (volatile u16 *)
CAST = r"\(\s*[A-Za-z_][\w\s]*\*[\s\*]*(?:const|volatile)?\s*\)"
CAST_LITERAL_RE = re.compile(CAST + r"[\s(]*(0[xX][0-9a-fA-F]+)")
# a name may follow an integer cast inside the pointer's parentheses
CAST_NAME_RE = re.compile(CAST + r"[\s(]*?(?:\(\s*(?:u32|s32|int|unsigned(?:\s+int|\s+long)?)\s*\)\s*)?"
                          r"([A-Za-z_]\w*)")
DEFINE_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)(?![\w(])[ \t]*(.*)$", re.M)
LITERAL_BODY_RE = re.compile(r"^\(*\s*(0[xX][0-9a-fA-F]+)[uUlL]*\s*\)*$")
IDENT_RE = re.compile(r"[A-Za-z_]\w*")


@dataclass
class Use:
    address: int
    region: str
    line: int


def region(address: int) -> str | None:
    for name, low, high in REGIONS:
        if low <= address <= high:
            return name
    return None


def strip_comments(text: str) -> str:
    """Blank out comments and string/char literals, keeping newlines and offsets."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
        else:
            out.append(c)
            i += 1
            continue
        out.append(re.sub(r"[^\n]", " ", text[i:j]))
        i = j
    return "".join(out)


def _body(text: str, match: re.Match) -> str:
    """A #define body, with backslash-continued lines joined."""
    body = match.group(2)
    end = match.end()
    while body.endswith("\\"):
        nl = text.find("\n", end + 1)
        nl = len(text) if nl < 0 else nl
        body = body[:-1] + " " + text[end + 1:nl]
        end = nl
    return body.strip()


def defines(text: str) -> tuple[dict[str, int], dict[str, int]]:
    """(literal, pointer) object-like macros: a bare address, or a body that casts one."""
    text = strip_comments(text)
    literal, pointer = {}, {}
    for m in DEFINE_RE.finditer(text):
        body = _body(text, m)
        lit = LITERAL_BODY_RE.match(body)
        if lit:
            literal[m.group(1)] = int(lit.group(1), 16)
            continue
        cast = CAST_LITERAL_RE.search(body)
        if cast and region(int(cast.group(1), 16)):
            pointer[m.group(1)] = int(cast.group(1), 16)
    return literal, pointer


def scan(text: str, literal_macros: dict[str, int] | None = None,
         pointer_macros: dict[str, int] | None = None) -> list[Use]:
    """Uses of fixed DS addresses: a literal in a pointer cast (in code or in a #define
    body, counted where written), a literal #define cast to a pointer (counted at the
    cast), and each mention of a header macro that casts an address."""
    clean = strip_comments(text)
    starts = [0] + [i + 1 for i, c in enumerate(clean) if c == "\n"]

    def line_of(pos: int) -> int:
        lo, hi = 0, len(starts)
        while hi - lo > 1:
            mid = (lo + hi) // 2
            lo, hi = (mid, hi) if starts[mid] <= pos else (lo, mid)
        return lo + 1

    local_literal, _ = defines(text)
    literal = {**(literal_macros or {}), **local_literal}
    found: list[tuple[int, int]] = []  # (position, address)
    for m in CAST_LITERAL_RE.finditer(clean):
        found.append((m.start(1), int(m.group(1), 16)))
    for m in CAST_NAME_RE.finditer(clean):
        if m.group(1) in literal:
            found.append((m.start(1), literal[m.group(1)]))
    if pointer_macros:
        define_lines = {line_of(m.start()) for m in DEFINE_RE.finditer(clean)}
        for m in IDENT_RE.finditer(clean):
            if m.group(0) in pointer_macros and line_of(m.start()) not in define_lines:
                found.append((m.start(), pointer_macros[m.group(0)]))
    uses = []
    for pos, address in sorted(found):
        name = region(address)
        if name:
            uses.append(Use(address, name, line_of(pos)))
    return uses


def header_macros(include_dir: Path) -> tuple[dict[str, int], dict[str, int]]:
    literal, pointer = {}, {}
    for path in sorted(include_dir.rglob("*.h")):
        lit, ptr = defines(path.read_text(encoding="utf-8", errors="replace"))
        literal.update(lit)
        pointer.update(ptr)
    return literal, pointer


def scan_tree(root: Path, sources: list[str]) -> dict[str, dict[str, list[str]]]:
    """region -> "0x%08x" -> ["source:line", ...] over the given decomp sources."""
    literal, pointer = header_macros(root / "include")
    result: dict[str, dict[str, list[str]]] = defaultdict(lambda: defaultdict(list))
    for source in sources:
        text = (root / source).read_text(encoding="utf-8", errors="replace")
        for use in scan(text, literal, pointer):
            result[use.region][f"0x{use.address:08x}"].append(f"{source}:{use.line}")
    return {r: dict(sorted(result[r].items())) for r in REGION_NAMES if r in result}


def write(report: dict, commit: str, out_dir: Path) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    path = out_dir / "hwaddr.json"
    path.write_text(json.dumps({"commit": commit, "regions": report}, indent=1) + "\n",
                    encoding="utf-8")
    return path
