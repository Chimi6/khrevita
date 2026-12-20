"""Build-time redirection of fixed DS addresses to the runtime's memory model.

The game's C uses fixed DS addresses as pointers (`*(vu16 *)0x04000304`, the
header macro `REG_DIVCNT`, tables of `(void *)0x05000200`). The Vita cannot map
memory there, so every such use is rewritten in a copy of the source to go
through `KHR_HW(address)` (`port/include/khr_hw.h`), which names host storage:
the I/O register array, the shared work area, palette, VRAM, OAM and the
fixed ITCM/DTCM ranges. The decomp itself is never edited.

What is rewritten (the same sites `hwaddr.py` counts):
- a hex literal right after a pointer cast: `(vu16 *)0x04000304` becomes
  `(vu16 *)KHR_HW(0x04000304)`, also `(vu16 *)(0x04001000 + 8)`;
- a `#define NAME 0x...` (in the file or in a header) used right after a pointer
  cast: `(u16 *)NAME` becomes `(u16 *)KHR_HW(NAME)`;
- a bare shared-work-area or DTCM address used as a number (also in a
  `#define`) becomes `KHR_HW_U(0x02fffc40)` (the host address as an integer);
- headers under `include/` that do either get a rewritten copy in an overlay
  include directory searched before the decomp's.

`KHR_HW` keeps a pointer type (`void *`), so offset arithmetic written as
`(T *)(BASE + 8)` still works: the literal became `KHR_HW(BASE)` and char
arithmetic on it matches the integer arithmetic. `mainram` addresses are left
alone: each one needs a look (docs/port/hwaddr.md). Registers whose reads have
side effects (the divider and square-root results, VCOUNT) go through
`KHR_HW_HOOK(address)`, a call into the register model, in function code; data
units always get the plain form, which is a constant address.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

from .hwaddr import CAST, DEFINE_RE, defines, region, strip_comments

REDIRECTED = {"io", "shared", "palette", "vram", "oam", "itcm", "dtcm"}
CAST_LITERAL_RE = re.compile(CAST + r"[\s(]*(0[xX][0-9a-fA-F]+)([uUlL]*)")
CAST_NAME_RE = re.compile(CAST + r"[\s(]*([A-Za-z_]\w*)")
HEADER = '#include "khr_hw.h"\n'

# Reads with side effects in the register model (port/runtime/khr_io.c). Kept in
# step with khr_io_hooked() there.
HOOKED = frozenset(
    list(range(0x040002a0, 0x040002b0)) +   # DIV_RESULT, DIVREM_RESULT
    list(range(0x040002b4, 0x040002b8)) +   # SQRT_RESULT
    [0x04000006, 0x04000280, 0x040002b0])   # VCOUNT, DIVCNT, SQRTCNT (busy bits)


EXPR_OK_RE = re.compile(r"^[\sA-Za-z0-9_()+\-*|&<>]+$")
NUMBER_RE = re.compile(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]*\b")


def expression_defines(text: str, known: dict[str, int]) -> dict[str, int]:
    """Object-like macros whose body is integer arithmetic over literals and macros
    already known, e.g. `#define HW_X (HW_MAIN_MEM + 0x007ffc30)`: name -> value."""
    from .hwaddr import _body
    clean = strip_comments(text)
    found: dict[str, int] = {}
    for m in DEFINE_RE.finditer(clean):
        body = _body(clean, m)
        if not body or not EXPR_OK_RE.match(body):
            continue
        names = set(re.findall(r"[A-Za-z_]\w*", NUMBER_RE.sub(" ", body)))
        if not names or not names <= (set(known) | set(found)):
            continue
        expr = NUMBER_RE.sub(lambda n: n.group(1), body)
        expr = re.sub(r"\b[A-Za-z_]\w*", lambda n: str({**known, **found}[n.group(0)]), expr)
        try:
            value = eval(expr, {"__builtins__": {}}, {})   # digits and operators only
        except Exception:
            continue
        if isinstance(value, int):
            found[m.group(1)] = value & 0xffffffff
    return found


def redirected(address: int) -> bool:
    return region(address) in REDIRECTED


CAST_PAREN_RE = re.compile(CAST + r"\s*\(")
# a hex literal that is an operand of + or - (a base address with an offset), or
# an arm of a conditional choosing between bases
ADDEND_RE = re.compile(r"(?<=[(+?:])(\s*)(0[xX][0-9a-fA-F]{7,8})([uUlL]*)(?=\s*[-+):])")


BARE_RE = re.compile(r"(?<![\w.])(0[xX]0?2(?:[7f]ff|7e[0-3])[0-9a-fA-F]{3})([uUlL]*)(?!\w)")
BARE_REGIONS = {"shared", "dtcm"}


def _in_directive(text: str, pos: int) -> bool:
    """On a preprocessor conditional line (#if, #elif), where no cast can go."""
    line = text.rfind("\n", 0, pos) + 1
    end = text.find("\n", pos)
    whole = text[line:end if end >= 0 else len(text)]
    stripped = whole.lstrip()
    if not stripped.startswith("#"):
        return False
    return not stripped[1:].lstrip().startswith("define")


def _matching_paren(text: str, start: int) -> int:
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def rewrite(text: str, literal_macros: dict[str, int] | None = None,
            hooks: bool = True) -> tuple[str, int]:
    """(new text, number of sites rewritten). `literal_macros` are header
    `#define NAME 0x...` values; the file's own are added."""
    clean = strip_comments(text)
    local, _ = defines(text)
    literal = {**(literal_macros or {}), **local}
    literal.update(expression_defines(text, literal))
    edits: list[tuple[int, int, str]] = []
    for m in CAST_LITERAL_RE.finditer(clean):
        address = int(m.group(1), 16)
        if redirected(address):
            macro = "KHR_HW_HOOK" if hooks and address in HOOKED else "KHR_HW"
            edits.append((m.start(1), m.end(2), f"{macro}({m.group(1)})"))
    for m in CAST_NAME_RE.finditer(clean):
        name = m.group(1)
        if name in literal and redirected(literal[name]):
            macro = "KHR_HW_HOOK" if hooks and literal[name] in HOOKED else "KHR_HW"
            edits.append((m.start(1), m.end(1), f"{macro}({name})"))
    # a base added inside the cast's parentheses: (u32 *)(index * 4 + 0x02fffdc4)
    for m in CAST_PAREN_RE.finditer(clean):
        start = m.end() - 1
        end = _matching_paren(clean, start)
        if end < 0:
            continue
        for lit in ADDEND_RE.finditer(clean, start, end + 1):
            address = int(lit.group(2), 16)
            if redirected(address):
                macro = "KHR_HW_HOOK" if hooks and address in HOOKED else "KHR_HW"
                edits.append((lit.start(2), lit.end(3), f"((char *){macro}({lit.group(2)}))"))
    # a bare shared-area or DTCM address used as a number (`return 0x2fffc40;`,
    # `#define STACK_LO 0x027e0280`): nothing else lives at those values. KHR_HW
    # passes host addresses through, so a macro rewritten here and again at a
    # cast still names the same storage.
    for m in BARE_RE.finditer(clean):
        if region(int(m.group(1), 16)) in BARE_REGIONS and not _in_directive(clean, m.start()):
            if not any(a <= m.start(1) < b for a, b, _ in edits):
                edits.append((m.start(1), m.end(2), f"KHR_HW_U({m.group(1)})"))
    edits = sorted(set(edits))
    if not edits:
        return text, 0
    edits.sort()
    out, pos, applied = [], 0, 0
    for start, end, new in edits:
        if start < pos:
            continue   # overlapping matches: the first wins
        out.append(text[pos:start])
        out.append(new)
        pos = end
        applied += 1
    out.append(text[pos:])
    return "".join(out), applied


def with_header(text: str, original: str) -> str:
    """Prepend the khr_hw.h include, keeping line numbers and the file name."""
    return f'{HEADER}#line 1 "{original}"\n{text}'


def header_literals(include_dir: Path) -> dict[str, int]:
    literal: dict[str, int] = {}
    for path in sorted(Path(include_dir).rglob("*.h")):
        lit, _ = defines(path.read_text(encoding="utf-8", errors="replace"))
        literal.update(lit)
    for _ in range(3):   # expressions over other headers' macros
        for path in sorted(Path(include_dir).rglob("*.h")):
            literal.update(expression_defines(
                path.read_text(encoding="utf-8", errors="replace"), literal))
    return literal


def overlay_headers(include_dir: Path, out_dir: Path, literal: dict[str, int]) -> list[str]:
    """Write rewritten copies of the headers that need one; return their paths
    relative to include_dir. Stale copies are removed."""
    include_dir, out_dir = Path(include_dir), Path(out_dir)
    written = []
    for path in sorted(include_dir.rglob("*.h")):
        rel = path.relative_to(include_dir).as_posix()
        text = path.read_text(encoding="utf-8-sig", errors="replace")
        new, count = rewrite(text, literal, hooks=True)
        if count:
            target = out_dir / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            _write(target, with_header(new, str(path)))
            written.append(rel)
    if out_dir.is_dir():
        keep = {out_dir / r for r in written}
        for old in out_dir.rglob("*.h"):
            if old not in keep:
                old.unlink()
    return written


def needs_rewrite(text: str, literal: dict[str, int]) -> bool:
    return rewrite(text, literal)[1] > 0


def rewrite_file(src: Path, out: Path, macros_json: Path, original: str | None = None,
                 data_unit: bool = False) -> int:
    literal = json.loads(Path(macros_json).read_text(encoding="utf-8"))
    text = Path(src).read_text(encoding="utf-8-sig", errors="replace")
    new, count = rewrite(text, literal, hooks=not data_unit)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    _write(Path(out), with_header(new, original or str(src)))
    return count


def _write(path: Path, text: str) -> None:
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


__all__ = ["rewrite", "with_header", "header_literals", "overlay_headers", "needs_rewrite",
           "rewrite_file", "HOOKED", "REDIRECTED", "DEFINE_RE"]
