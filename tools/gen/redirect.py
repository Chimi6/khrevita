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
  cast: `(u16 *)NAME` becomes `(u16 *)KHR_HW(NAME)`, also through an integer
  cast, `(vu16 *)((u32)NAME + id * 4)`;
- in generated leaf units, `u32 valueN = 0x04001000U;` (any modelled region)
  becomes `KHR_HW_U(...)`;
- an I/O register address given to a call as a plain integer argument
  (`G2x_SetBlendAlpha_(0x04001050, ...)`) or listed in an initialiser (a table of
  register addresses) becomes `KHR_HW_U(...)` (single-bit values are masks: kept);
  a named register plus an offset too (`G2x_SetBlendBrightness(REG_DISPCNT_ADDR + 0x50, ...)`);
- a bare shared-work-area or DTCM address used as a number (also in a
  `#define`) becomes `KHR_HW_U(0x02fffc40)` (the host address as an integer);
- headers under `include/` that do either get a rewritten copy in an overlay
  include directory searched before the decomp's.

A register block's base added to an integer (`addr += HW_REG_BASE;`, a register's offset read from a table)
maps the sum: `addr = KHR_HW_U(addr + HW_REG_BASE);`.

Also (an ABI rule, not an address): a function declared or defined to return a
struct or union by value gets `__attribute__((callee_pop_aggregate_return(0)))`.
mwcc returns such values through a hidden pointer in r0 that is simply the
first argument, so the decomp often declares the same routine as
`void f(T *out, ...)` in one unit and `T f(...)` in another; on i386 the callee
of a `T f(...)` pops the hidden pointer and the two forms disagree by 4 bytes of
stack. With the attribute the caller pops it, as for the out-pointer form.

Also (a layout rule): a run of bit-fields followed by an ordinary member gets an
unnamed zero-width bit-field of the run's type after it (`u32 :0;`). GCC puts a
`u8`/`u16` member that follows `u32 a : 7; u32 b : 1;` into the bit-fields'
unused bytes (offset +1); mwcc starts it after the whole container (+4), as the
ROM's offsets show (the field session's music state at 0x27f8, after the flags at
0x214). The zero-width field makes GCC do the same.

Also (a layout rule): 64-bit members are 4-aligned, as mwcc lays them out (ATPCS) and the
decomp's offsets assume. i386 already does this; the ARM EABI (the Vita) aligns them to 8.
A `typedef` of `long long`/`double` (`u64`, `s64`, and through them `OSTick`) gets
`__attribute__((aligned(4)))`, and `long long`/`double` written directly in a struct or
union body become `khr_s64_a4`/`khr_u64_a4`/`khr_f64_a4` (typedefs with that alignment,
`port/include/khr_hw.h`). A typedef may lower alignment; sizes and argument passing are
unchanged.

Also (an ABI rule): a variadic function's argument list. The decomp takes it as the address after the
last named parameter's (`((u32)&fmt & ~3) + 4`, also as the `va_start` macro, or `&mode` handed on as a
list that starts at the parameter itself), which is the stack only as mwcc lays it out: the compiler may
keep `fmt` anywhere (under AddressSanitizer it does). These become `KHR_VA_U(fmt)`, the compiler's own
`va_start` (`port/include/khr_hw.h`), and `KHR_VA_U(mode) - 4`.

Also (an ABI rule): a function defined with an 8- or 16-bit result returns `int`, its value converted at each
`return`. On ARM the callee widens such a result, and the decomp often declares the function `int` where it is
called; on i386 the upper half of eax is whatever the callee left there (`u16 FixedPointAtan2` gave
0xffffa000 for 0xa000, and its callers indexed a table with it).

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
# hex, or a decimal of 8 digits or more (`(*(Actor **)34417696)`, ov053-057)
CAST_LITERAL_RE = re.compile(CAST + r"[\s(]*(0[xX][0-9a-fA-F]+|[1-9][0-9]{7,9}(?![0-9xX]))([uUlL]*)")
# also through an integer cast in the pointer's parentheses:
# `(vu16 *)((u32)REG_TM0CNT_H_ADDR + id * 4)` (the SDK's timer inlines)
CAST_NAME_RE = re.compile(CAST + r"[\s(]*?(?:\(\s*(?:u32|s32|int|unsigned(?:\s+int|\s+long)?)\s*\)\s*)?"
                          r"([A-Za-z_]\w*)")
HEADER = '#include "khr_hw.h"\n'

# Reads with side effects in the register model (port/runtime/khr_io.c). Kept in
# step with khr_io_hooked() there.
HOOKED = frozenset(
    list(range(0x040002a0, 0x040002b0)) +   # DIV_RESULT, DIVREM_RESULT
    list(range(0x040002b4, 0x040002b8)) +   # SQRT_RESULT
    [0x04000006, 0x04000280, 0x040002b0])   # VCOUNT, DIVCNT, SQRTCNT (busy bits)


EXPR_OK_RE = re.compile(r"^[\sA-Za-z0-9_()+\-*|&<>]+$")
NUMBER_RE = re.compile(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]*\b")


# an I/O register's address handed to a routine as a plain integer argument
# (`G2x_SetBlendAlpha_(0x04001050, ...)`), or listed in an initialiser
# (`const u32 data_020530d4[8] = {0x04000008, ...}`, NNS G2D's BGnCNT table):
# the code stores through it
REG_ARG_RE = re.compile(r"(?<=[({,])(\s*)(0[xX]0?400[01][0-9a-fA-F]{3})([uUlL]*)(?=\s*[,)}])")
# the same with a `#define` name for the address (`SetBgOffsetAt(REG_BG2OFS_ADDR, h, v)`)
REG_ARG_NAME_RE = re.compile(r"(?<=[({,])(\s*)([A-Za-z_]\w*)(?=\s*[,)}])")
# a named register base plus an offset as a call argument: `f(REG_DISPCNT_ADDR + 0x50, ...)`
REG_ARG_SUM_RE = re.compile(r"(?<=[({,])(\s*)(([A-Za-z_]\w*)\s*\+\s*(0[xX][0-9a-fA-F]+|\d+))(?=\s*[,)])")
AGGREGATE_ATTR = "__attribute__((callee_pop_aggregate_return(0))) "
# `typedef struct [tag] { ... } Name[, *PName];` and `typedef struct tag Name;`
TYPEDEF_BODY_RE = re.compile(r"typedef\s+(?:struct|union)\b[^;{]*\{", re.S)
TYPEDEF_TAG_RE = re.compile(r"typedef\s+(?:struct|union)\s+\w+\s+(\w+)\s*;")
# a declaration or definition of a function returning a named type, at a line start
FUNC_DECL_RE = re.compile(
    r"(?m)^[ \t]*(?:(?:static|extern|inline|__inline|__inline__|const|volatile)\s+)*"
    r"(?:(struct|union)\s+)?([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*\(")
_header_aggregates: set[str] | None = None


def aggregate_types(text: str) -> set[str]:
    """Typedef names of struct and union types defined in `text`."""
    names: set[str] = set(TYPEDEF_TAG_RE.findall(text))
    for m in TYPEDEF_BODY_RE.finditer(text):
        end = _matching_brace(text, m.end() - 1)
        if end < 0:
            continue
        tail = re.match(r"\s*([^;]*);", text[end + 1:])
        if tail:
            for part in tail.group(1).split(","):
                part = part.strip()
                if re.fullmatch(r"[A-Za-z_]\w*", part):
                    names.add(part)
    return names


def _matching_brace(text: str, start: int) -> int:
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return -1


def header_aggregates() -> set[str]:
    """Struct typedef names from the decomp's include/ (read once)."""
    global _header_aggregates
    if _header_aggregates is None:
        root = Path(__file__).resolve().parents[2] / "external" / "kh-recoded-decomp" / "include"
        found: set[str] = set()
        for path in sorted(root.rglob("*.h")) if root.is_dir() else []:
            found |= aggregate_types(strip_comments(path.read_text(encoding="utf-8", errors="replace")))
        _header_aggregates = found
    return _header_aggregates


def aggregate_return_edits(clean: str) -> list[tuple[int, int, str]]:
    """Insertions of AGGREGATE_ATTR before each function declaration or definition
    returning a struct or union by value."""
    types = aggregate_types(clean) | header_aggregates()
    edits = []
    for m in FUNC_DECL_RE.finditer(clean):
        if m.group(1) or m.group(2) in types:
            if m.group(2) in ("return", "else", "typedef", "case", "goto", "sizeof"):
                continue
            start = m.start() + len(m.group(0)) - len(m.group(0).lstrip())
            edits.append((start, start, AGGREGATE_ATTR))
    return edits


# a struct or union body's opening brace
STRUCT_BODY_RE = re.compile(r"\b(?:struct|union)\b[^;{}()]*\{")
# a bit-field declaration: `u32 flag : 1;`, `unsigned int : 3;`
BITFIELD_RE = re.compile(
    r"(?<![\w,(])((?:(?:const|volatile|signed|unsigned)\s+)*[A-Za-z_]\w*"
    r"(?:\s+(?:int|short|char|long))?)\s+(?:[A-Za-z_]\w*\s*)?:\s*\d+\s*;")


def bitfield_container_edits(clean: str) -> list[tuple[int, int, str]]:
    """Insertions of a zero-width bit-field after each run of bit-fields that an
    ordinary member follows (see the module docstring)."""
    edits = []
    bodies = []
    for b in STRUCT_BODY_RE.finditer(clean):
        end = _matching_brace(clean, b.end() - 1)
        if end > 0:
            bodies.append((b.end(), end))
    for m in BITFIELD_RE.finditer(clean):
        if not any(lo <= m.start() < hi for lo, hi in bodies):
            continue   # `c ? x : 0;` in code
        rest = re.match(r"\s*", clean[m.end():])
        nxt = m.end() + rest.end()
        if nxt >= len(clean) or clean[nxt] in "}#" or BITFIELD_RE.match(clean, nxt):
            continue
        edits.append((m.end(), m.end(), f" {m.group(1)} : 0;"))
    return edits


# `long long` in any spelling, `double`
LONGLONG_RE = re.compile(r"\b(?:(unsigned|signed)\s+)?long\s+long(?:\s+(unsigned|signed))?(?:\s+int)?\b")
DOUBLE_RE = re.compile(r"(?<!long )\bdouble\b")
TYPEDEF64_RE = re.compile(
    r"\btypedef\s+(?:(?:const|volatile)\s+)*(?:(?:unsigned|signed)\s+)?(?:long\s+long(?:\s+int)?|double)"
    r"\s+([A-Za-z_]\w*)\s*;")
ALIGN4 = " __attribute__((aligned(4)))"


def align64_edits(clean: str) -> list[tuple[int, int, str]]:
    """64-bit members 4-aligned (see the module docstring)."""
    edits = []
    for m in TYPEDEF64_RE.finditer(clean):
        edits.append((m.end(1), m.end(1), ALIGN4))
    for b in STRUCT_BODY_RE.finditer(clean):
        end = _matching_brace(clean, b.end() - 1)
        if end < 0:
            continue
        for m in LONGLONG_RE.finditer(clean, b.end(), end):
            unsigned = "unsigned" in (m.group(1), m.group(2))
            edits.append((m.start(), m.end(), "khr_u64_a4" if unsigned else "khr_s64_a4"))
        for m in DOUBLE_RE.finditer(clean, b.end(), end):
            edits.append((m.start(), m.end(), "khr_f64_a4"))
    return edits


# `((u32)&fmt & ~3u) + 4`: the arguments after the last named one
VA_LIST_RE = re.compile(r"\(\s*\(\s*(?:unsigned\s+int|int|u32)\s*\)\s*&\s*\(?\s*([A-Za-z_]\w*)\s*\)?\s*&\s*~3[uU]?\s*\)"
                        r"\s*\+\s*4\b")
VARIADIC_DEF_RE = re.compile(r"([A-Za-z_]\w*)\s*,\s*\.\.\.\s*\)\s*\{")


def variadic_edits(clean: str) -> list[tuple[int, int, str]]:
    """The arguments of variadic functions (see the module docstring)."""
    edits = [(m.start(), m.end(), f"KHR_VA_U({m.group(1)})") for m in VA_LIST_RE.finditer(clean)]
    for m in VARIADIC_DEF_RE.finditer(clean):
        end = _matching_brace(clean, m.end() - 1)
        for use in re.finditer(r"(?<=[(,])\s*&\s*%s\s*(?=[,)])" % m.group(1), clean[m.end():end]):
            edits.append((m.end() + use.start(), m.end() + use.end(), f"(void *)(KHR_VA_U({m.group(1)}) - 4)"))
    return edits


NARROW = r"(?:u8|s8|u16|s16|fx16|(?:unsigned\s+|signed\s+)?(?:char|short(?:\s+int)?))"
NARROW_DEF_RE = re.compile(r"(?m)^(%s)\s+([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{" % NARROW)
RETURN_RE = re.compile(r"\breturn\b([^;]+);")


def narrow_result_edits(clean: str) -> list[tuple[int, int, str]]:
    """8- and 16-bit results returned as int (see the module docstring)."""
    edits = []
    for m in NARROW_DEF_RE.finditer(clean):
        end = _matching_brace(clean, m.end() - 1)
        if end < 0:
            continue
        edits.append((m.start(1), m.end(1), "int"))
        for decl in re.finditer(r"(?m)^(?:[ \t]*extern\s+)?(%s)\s+%s\s*\([^;{}]*\)\s*;" % (NARROW, m.group(2)), clean):
            edits.append((decl.start(1), decl.end(1), "int"))
        for r in RETURN_RE.finditer(clean, m.end(), end):
            edits.append((r.start(1), r.start(1), f" ({m.group(1)})("))
            edits.append((r.end(1), r.end(1), ")"))
    return edits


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

# `+ 0x440` (or a decimal) after such a base, not bound tighter to what follows
CONST_OFFSET_RE = re.compile(r"\s*\+\s*(0[xX][0-9a-fA-F]+|\d+)([uUlL]*)(?=\s*[-+):?,;]|\s*$)")


BARE_RE = re.compile(r"(?<![\w.])(0[xX]0?2(?:[7f]ff|7e[0-3])[0-9a-fA-F]{3})([uUlL]*)(?!\w)")
BARE_REGIONS = {"shared", "dtcm"}
# generated leaf units hold an address in a local first: `u32 value0 = 0x4001000U;`
LEAF_RE = re.compile(r"\bu32\s+value\d+\s*=\s*(0[xX]0?[4-7][0-9a-fA-F]{6})([uUlL]*)\s*;")
# the base of a palette, VRAM or OAM block in an integer addition, outside a
# cast (`MIi_CpuCopy16(src, offset + 0x5000000, size)`)
BASE_ADD_RE = re.compile(
    r"(?:(?<=\+)|(?<=\+ ))(0[xX]0?(?:5000[04]00|6[0246]00000|6800000|7000[04]00))([uUlL]*)(?!\w)"
    r"|(?<![\w.])(0[xX]0?(?:5000[04]00|6[0246]00000|6800000|7000[04]00))([uUlL]*)(?=\s*\+)")
# a base added to an integer that is cast later: `addr += HW_REG_BASE;` (a register's offset from a table)
BASE_INCREMENT_RE = re.compile(r"\b([A-Za-z_]\w*)(\s*)\+=(\s*)([A-Za-z_]\w*|0[xX][0-9a-fA-F]+[uUlL]*)(?=\s*;)")
MAIN_RE = re.compile(r"(?<![\w.])(0[xX]0?(?:2[0-9a-fA-F]{6}|1ff[89a-fA-F][0-9a-fA-F]{3}))([uUlL]*)(?!\w)")


def _initialiser_element(text: str, start: int, end: int) -> bool:
    """`(void *)0x...` standing alone as an element of a brace initialiser."""
    before = text[:start].rstrip()
    after = text[end:].lstrip()
    return before.endswith(("{", ",")) and after.startswith((",", "}"))


def _register_table(text: str, pos: int) -> bool:
    """In a data unit, a register-looking word at `pos` is a register address only when
    its brace initialiser lists nothing else: `{0x04000008, 0x0400000A, ...}` (the BG
    control registers, data_020530d4) is a register table, while 0x04000002 among
    0x00800080, 0x01000000, ... (NNS G2D's BG size table, data_02053034) is two
    halfwords. Outside a brace list the word stays a register."""
    depth, start = 0, -1
    for i in range(pos - 1, -1, -1):
        c = text[i]
        if c == "}":
            depth += 1
        elif c == "{":
            if depth == 0:
                start = i
                break
            depth -= 1
    if start < 0:
        return True
    end = start + 1
    depth = 0
    while end < len(text):
        c = text[end]
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                break
            depth -= 1
        end += 1
    words = re.findall(r"\b0[xX][0-9a-fA-F]+|\b\d+\b", text[start + 1:end])
    return all(int(w, 0) == 0 or region(int(w, 0)) == "io" for w in words)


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
            hooks: bool = True, symbols: dict[int, str] | None = None) -> tuple[str, int]:
    """(new text, number of sites rewritten). `literal_macros` are header
    `#define NAME 0x...` values; the file's own are added. `symbols` (DS address ->
    dsd name, for the unit's module and arm9) turns a main-RAM literal that is
    exactly a global's address into that global's native address."""
    clean = strip_comments(text)
    local, _ = defines(text)
    literal = {**(literal_macros or {}), **local}
    literal.update(expression_defines(text, literal))
    edits: list[tuple[int, int, str]] = []
    used: dict[str, str] = {}

    def symbol_at(address: int) -> str | None:
        if symbols and region(address) in ("mainram", "itcm"):
            name = symbols.get(address)
            if name:
                used[name] = f"khr_sym_{name}"
                return f"((unsigned int)khr_sym_{name})"
        return None

    for m in CAST_LITERAL_RE.finditer(clean):
        address = int(m.group(1), 0)
        sym = symbol_at(address)
        if sym:
            edits.append((m.start(1), m.end(2), sym))
        elif not hooks and _initialiser_element(clean, m.start(), m.end()):
            # a data unit's table word that only looks like an address (the decomp
            # writes every word of a dumped table as `(void *)0x...`): sine-table pairs
            # (0x07FE0804), byte patterns (0x06060606). No data unit's table holds a real
            # hardware address in this form; the plain number is the ROM's.
            continue
        elif redirected(address):
            inner, stop = m.group(1), m.end(2)
            # `(T *)(0x04000000 + 0x440)`: inside the parentheses (not pointer arithmetic), a
            # constant offset goes in with the base (see the addend rule below)
            offset = CONST_OFFSET_RE.match(clean, m.end(2))
            gap = m.start(1)
            while gap > m.start() and clean[gap - 1] in " \t\n(":
                gap -= 1
            if offset and "(" in clean[gap:m.start(1)]:
                address = (address + int(offset.group(1), 0)) & 0xffffffff
                inner, stop = clean[m.start(1):offset.end(1)], offset.end(2)
            macro = "KHR_HW_HOOK" if hooks and address in HOOKED else "KHR_HW"
            edits.append((m.start(1), stop, f"{macro}({inner})"))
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
            # a constant offset right after the base goes inside, so the whole address is
            # mapped: `(0x04000000 + 0x440)` is a geometry command port (KHR_HW's GX hook),
            # not the I/O block's start plus 0x440
            offset = CONST_OFFSET_RE.match(clean, lit.end(3), end)
            if offset and redirected(address):
                address = (address + int(offset.group(1), 0)) & 0xffffffff
                inner = clean[lit.start(2):offset.end(1)]
                stop = offset.end(2)
            else:
                inner, stop = lit.group(2), lit.end(3)
            if redirected(address):
                macro = "KHR_HW_HOOK" if hooks and address in HOOKED else "KHR_HW"
                edits.append((lit.start(2), stop, f"((char *){macro}({inner}))"))
    # a bare shared-area or DTCM address used as a number (`return 0x2fffc40;`,
    # `#define STACK_LO 0x027e0280`): nothing else lives at those values. KHR_HW
    # passes host addresses through, so a macro rewritten here and again at a
    # cast still names the same storage.
    for m in BARE_RE.finditer(clean):
        if region(int(m.group(1), 16)) in BARE_REGIONS and not _in_directive(clean, m.start()):
            if not any(a <= m.start(1) < b for a, b, _ in edits):
                edits.append((m.start(1), m.end(2), f"KHR_HW_U({m.group(1)})"))
    # a main-RAM global's address held as a number (`u32 p = 0x2056f64U;`), in
    # function code: the global's native address, through an asm-label alias so
    # the file's own declaration of the name (any type) does not clash
    for m in LEAF_RE.finditer(clean):
        address = int(m.group(1), 16)
        if redirected(address) and not any(a <= m.start(1) < b for a, b, _ in edits):
            hook = hooks and address in HOOKED
            edits.append((m.start(1), m.end(2),
                          f"KHR_U(KHR_HW_HOOK({m.group(1)}))" if hook else f"KHR_HW_U({m.group(1)})"))
    if hooks:
        for m in BASE_INCREMENT_RE.finditer(clean):
            base = literal.get(m.group(4))
            if base is None and m.group(4)[0] == "0":
                base = int(re.sub(r"[uUlL]+$", "", m.group(4)), 16)
            if base is None or base & 0xffffff or not redirected(base):
                continue
            edits.append((m.start(), m.end(), f"{m.group(1)} = KHR_HW_U({m.group(1)} + {m.group(4)})"))
    if hooks:   # function code only (data units keep their constants)
        for m in BASE_ADD_RE.finditer(clean):
            g = 1 if m.group(1) else 3
            if _in_directive(clean, m.start()) or any(a <= m.start(g) < b for a, b, _ in edits):
                continue
            edits.append((m.start(g), m.end(g + 1), f"KHR_HW_U({m.group(g)})"))
    if symbols:
        for m in MAIN_RE.finditer(clean):
            address = int(m.group(1), 16)
            name = symbols.get(address)
            if (name is None or region(address) not in ("mainram", "itcm")
                    or _in_directive(clean, m.start())):
                continue
            if any(a <= m.start(1) < b for a, b, _ in edits):
                continue
            used[name] = f"khr_sym_{name}"
            edits.append((m.start(1), m.end(2), f"((unsigned int)khr_sym_{name})"))
    if True:   # register addresses passed as call arguments or listed in initialisers
        for m in REG_ARG_RE.finditer(clean):
            address = int(m.group(2), 16)
            if address & (address - 1) == 0 or _in_directive(clean, m.start()):
                continue   # a single bit is a mask, not an address
            if not hooks and not _register_table(clean, m.start(2)):
                continue   # a data unit's number that only looks like a register
            if any(a <= m.start(2) < b for a, b, _ in edits):
                continue
            edits.append((m.start(2), m.end(3), f"KHR_HW_U({m.group(2)})"))
        for m in REG_ARG_NAME_RE.finditer(clean):
            address = literal.get(m.group(2))
            if (address is None or address & (address - 1) == 0 or region(address) != "io"
                    or _in_directive(clean, m.start())):
                continue
            if any(a <= m.start(2) < b for a, b, _ in edits):
                continue
            edits.append((m.start(2), m.end(2), f"KHR_HW_U({m.group(2)})"))
        for m in REG_ARG_SUM_RE.finditer(clean):
            base = literal.get(m.group(3))
            if base is None or region(base) != "io" or not hooks or _in_directive(clean, m.start()):
                continue
            address = base + int(m.group(4), 0)
            if address & (address - 1) == 0 or region(address) != "io":
                continue
            if any(a < m.end(2) and m.start(2) < b for a, b, _ in edits):
                continue
            edits.append((m.start(2), m.end(2), f"KHR_HW_U({m.group(2)})"))
    if hooks:   # function code: the aggregate-return rule (see the module docstring)
        edits += aggregate_return_edits(clean)
        edits += variadic_edits(clean)
        edits += narrow_result_edits(clean)
    edits += bitfield_container_edits(clean)
    edits += align64_edits(clean)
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
    if used:
        decls = "".join(f'extern char {alias}[] __asm__("{name}");\n'
                        for name, alias in sorted(used.items()))
        out.insert(0, f"{decls}#line 1\n")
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


def needs_rewrite(text: str, literal: dict[str, int], symbols: dict[int, str] | None = None,
                  data_unit: bool = False) -> bool:
    return rewrite(text, literal, not data_unit, None if data_unit else symbols)[1] > 0


def module_of(source: str) -> str:
    """The module a decomp source belongs to, from its path (src/<module>/...)."""
    parts = source.replace("\\", "/").split("/")
    return parts[1] if len(parts) > 2 and parts[0] == "src" else "arm9"


def symbol_table(all_symbols: dict[str, dict[int, str]], module: str) -> dict[int, str]:
    """Data symbols a unit of `module` can name by address: its module's, then
    arm9's and the ITCM's (always loaded); last, data another overlay alone
    defines at that address (the "_definite" table)."""
    table = dict(all_symbols.get("_definite", {}))   # another module's, defined for sure
    table.update(all_symbols.get("itcm", {}))
    table.update(all_symbols.get("arm9", {}))
    if module != "arm9":
        table.update(all_symbols.get(module, {}))
    return table


def rewrite_file(src: Path, out: Path, macros_json: Path, original: str | None = None,
                 data_unit: bool = False, symbols_json: Path | None = None,
                 module: str = "arm9") -> int:
    literal = json.loads(Path(macros_json).read_text(encoding="utf-8"))
    symbols = None
    if symbols_json and not data_unit:
        raw = json.loads(Path(symbols_json).read_text(encoding="utf-8"))
        symbols = symbol_table({m: {int(a, 16): n for a, n in t.items()} for m, t in raw.items()},
                               module)
    text = Path(src).read_text(encoding="utf-8-sig", errors="replace")
    new, count = rewrite(text, literal, hooks=not data_unit, symbols=symbols)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    _write(Path(out), with_header(new, original or str(src)))
    return count


def _write(path: Path, text: str) -> None:
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


__all__ = ["rewrite", "with_header", "header_literals", "overlay_headers", "needs_rewrite",
           "rewrite_file", "HOOKED", "REDIRECTED", "DEFINE_RE"]
