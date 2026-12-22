"""Symbol resolution for the native link: renames, aliases, stubs and a report.

Game units name each other by DS-address-suffixed names that need not agree: one
unit calls `OS_DisableIrqMask` while the unit at that address defines
`OS_DisableIrqMask_02001f8c`. Each C unit's `bindings` (matches.json) give the DS
address behind every external name, so a reference resolves to the native name
defined at that (module, address). The rules, in order:

1. Canonical names. At each (module, address) the name an object defines wins:
   a C unit's `source_symbol`, or a data unit's global whose name ends in that
   address. Elsewhere the dsd name from `symbols.txt` is used, and becomes a stub.
2. Duplicate definitions (one global defined by two objects): the object in the
   earliest module (arm9, itcm, dtcm, ov000...) keeps the name; the others are
   renamed `<name>__<module>` in their own object. A name a host library defines
   (libc, libm, SDL2, or `main`) is renamed `khr_game_<name>` so the game never
   interposes on the host.
3. The owner of a bound address: the module the DS relocations inside the
   referencing function name for that target; else the referencing module, arm9,
   itcm or dtcm if one has a symbol there; else the module whose range holds it;
   else the address is absolute (I/O, BIOS) and gets an `abs_<address>` symbol.
4. A reference without a binding (data units, compiler helpers) keeps its name if
   an object defines it or a host library does; else it is looked up by name in the
   dsd symbols and matched C names (own module first, then arm9, itcm, dtcm).
5. A reference named differently from its target becomes a linker alias
   (`name = target;`) when no object defines the name, no host library does and
   every reference agrees on the target; otherwise it is renamed in the referring
   object with objcopy.
6. Targets nothing defines become stubs: functions log their name, module and DS
   address once and abort; data gets zeroed placeholder storage sized to the gap
   before the next DS symbol (at most 1 MiB, at least 4 bytes).
"""

from __future__ import annotations

import json
import re
import subprocess
from collections import defaultdict
from dataclasses import asdict, dataclass, field
from pathlib import Path

from . import elf32
from .decomp import ToolError

CONFIG = Path("config/bk9e/arm9")
SYMBOL_RE = re.compile(r"^(\S+) kind:(\w+)(?:\(([^)]*(?:\([^)]*\))?[^)]*)\))? addr:0x([0-9a-f]+)")
SPAN_RE = re.compile(r"^\s*(\S+)\s+start:0x([0-9a-f]+) end:0x([0-9a-f]+) kind:(\w+)", re.M)
NAMED_MODULE_RE = re.compile(r"^(?:func|data)_(ov\d{3}|itcm|dtcm|arm9)_[0-9a-f]{8}$")
RELOC_RE = re.compile(r"^from:0x([0-9a-f]+) kind:\S+ to:0x([0-9a-f]+)(?: add:\S+)? module:(\S+)")
SUFFIX_RE = re.compile(r"_([0-9a-f]{8})$")
# a data unit's file-scope definitions: "u8 name[4] = {", "void (*name[2])(void) = {", "void *name;"
DEFINITION_RE = re.compile(r"^(?!extern|typedef|static|#|\s|\})[^\n;=()]*?\(?\*?\b(\w+)(?:\[[^\]]*\])*\)?"
                           r"(?:\([^)\n]*\))?\s*[=;]", re.M)
RESERVED_HOST = {"main", "_start", "_init", "_fini", "environ", "errno"}
DATA_STUB_MAX = 1 << 20
DATA_STUB_DEFAULT = 4096
# Every module's data units (.data, .rodata, .bss) are laid out as on the DS, in
# one host image per module at their DS offsets: the decomp splits data at dsd
# symbols, not at struct bounds, so a struct may run across several units and
# only the DS layout keeps it whole. The DTCM and ITCM images are the runtime's
# fixed-address storage (khr_hw.h), below the stacks the SDK places there by
# address; other modules get `khr_image_<module>`, generated with the stubs.
FIXED_IMAGES = {"dtcm": ("khr_hw_dtcm", 0x027e0000), "itcm": ("khr_hw_itcm", 0x01ff8000)}


@dataclass
class DsdSymbol:
    name: str
    kind: str      # function, data, bss, label
    address: int
    size: int      # 0 when symbols.txt has none
    thumb: bool = False
    ambiguous: bool = False  # dsd could not tell what the address holds in this module


@dataclass
class Module:
    name: str
    symbols: dict[int, DsdSymbol] = field(default_factory=dict)
    spans: list[tuple[str, int, int]] = field(default_factory=list)   # (kind, start, end)
    relocs: dict[int, tuple[int, str]] = field(default_factory=dict)  # from -> (to, module text)

    def range(self) -> tuple[int, int]:
        if not self.spans:
            return (0, 0)
        return (min(s for _, s, _ in self.spans), max(e for _, _, e in self.spans))

    def span_of(self, address: int) -> tuple[str, int, int] | None:
        return next((s for s in self.spans if s[1] <= address < s[2]), None)


@dataclass
class Unit:
    source: str
    module: str
    kind: str                      # "c" or "data"
    symbol: str = ""               # dsd name (C units)
    source_symbol: str = ""
    address: int | None = None     # C: function start; data: section start
    size: int = 0
    end: int = 0
    bindings: dict[str, int] = field(default_factory=dict)
    bss: bool = False              # data units: an uninitialised section
    definitions: list[str] = field(default_factory=list)   # data units: globals in source order
    addresses: dict[str, int] = field(default_factory=dict)  # data units: globals with no address suffix

    def address_of(self, name: str) -> int | None:
        """The DS address of a definition: its suffix, or what place_unsuffixed found."""
        m = SUFFIX_RE.search(name)
        return int(m.group(1), 16) if m else self.addresses.get(name)


@dataclass
class Stub:
    name: str
    kind: str          # "func" or "data"
    module: str
    address: int | None
    size: int
    reason: str
    label: str = ""    # readable name from asm_matches.json, when the decomp has one


@dataclass
class Resolution:
    renames: dict[str, dict[str, str]] = field(default_factory=dict)   # source -> {old: new}
    weaken: dict[str, set[str]] = field(default_factory=dict)          # source -> names
    aliases: dict[str, str] = field(default_factory=dict)              # name -> target expr
    stubs: dict[str, Stub] = field(default_factory=dict)
    duplicates: list[dict] = field(default_factory=list)
    host_renamed: dict[str, str] = field(default_factory=dict)          # "source:name" -> new
    left_to_host: dict[str, list[str]] = field(default_factory=dict)    # name -> sources
    absolutes: dict[str, int] = field(default_factory=dict)
    interior: list[str] = field(default_factory=list)
    problems: list[str] = field(default_factory=list)
    overridden: list[str] = field(default_factory=list)                 # "source:name"
    placed: list[tuple[str, str, str, int, int, bool]] = field(default_factory=list)
    # (module, name, init name, offset, size, has initial data)
    images: dict[str, tuple[str, int, int]] = field(default_factory=dict)  # module -> array, base, size
    stub_relocs: list[tuple[str, int, str]] = field(default_factory=list)
    # (data stub, offset, target expression): pointers in ROM-filled stubs (khr_romfill.c)
    ambiguous: list[dict] = field(default_factory=list)
    # references whose DS relocation names several overlays, with what each holds there and the choice
    dispatch: dict[str, tuple[int, list[tuple[str, str]]]] = field(default_factory=dict)
    # thunk name -> (DS address, [(module, target)]): calls to an address that
    # several overlays which can be loaded with the caller hold (khr_overlay_pick)


def host_storage(address: int) -> str | None:
    """The runtime's storage behind a fixed DS address (as KHR_HW in
    port/include/khr_hw.h maps it), as a linker expression; None outside the
    modelled regions (overlay ids, sizes and other plain numbers)."""
    if 0x04000000 <= address <= 0x04ffffff:
        off = (address & 0x1fff if address < 0x04002000 else
               0x2000 + (address & 0xfff) if address & 0x00f00000 == 0x00100000 else
               0x3000 + (address & 0xfff))
        return f"khr_hw_io + {off:#x}"
    if 0x027ff000 <= address <= 0x027fffff or 0x02fff000 <= address <= 0x02ffffff:
        return f"khr_hw_shared + {address & 0xfff:#x}"
    if 0x027e0000 <= address <= 0x027e3fff:
        return f"khr_hw_dtcm + {address & 0x3fff:#x}"
    if 0x05000000 <= address <= 0x05ffffff:
        return f"khr_hw_pal + {address & 0x7ff:#x}"
    if 0x07000000 <= address <= 0x07ffffff:
        return f"khr_hw_oam + {address & 0x7ff:#x}"
    return None


def module_order(name: str) -> tuple:
    return ({"arm9": 0, "itcm": 1, "dtcm": 2}.get(name, 3), name)


def _module_dir(root: Path, name: str) -> Path:
    base = root / CONFIG
    return base if name == "arm9" else base / name if name in ("itcm", "dtcm") \
        else base / "overlays" / name


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8") if path.is_file() else ""


def load_modules(root: Path) -> dict[str, Module]:
    base = root / CONFIG
    names = ["arm9"] + [n for n in ("itcm", "dtcm") if (base / n).is_dir()]
    if (base / "overlays").is_dir():
        names += sorted(p.name for p in (base / "overlays").iterdir()
                        if re.fullmatch(r"ov\d{3}", p.name))
    modules = {}
    for name in names:
        d = _module_dir(root, name)
        m = Module(name)
        for line in _read(d / "symbols.txt").splitlines():
            found = SYMBOL_RE.match(line)
            if not found or found.group(2) == "label":
                continue
            size = re.search(r"size=0x([0-9a-f]+)", found.group(3) or "")
            address = int(found.group(4), 16)
            m.symbols.setdefault(address, DsdSymbol(found.group(1), found.group(2), address,
                                                    int(size.group(1), 16) if size else 0,
                                                    "thumb" in (found.group(3) or ""),
                                                    line.rstrip().endswith(" ambiguous")))
        header = _read(d / "delinks.txt").split("\n\n", 1)[0]
        m.spans = [(kind, int(a, 16), int(b, 16)) for _, a, b, kind in SPAN_RE.findall(header)]
        for line in _read(d / "relocs.txt").splitlines():
            found = RELOC_RE.match(line)
            if found:
                m.relocs[int(found.group(1), 16)] = (int(found.group(2), 16), found.group(3))
        modules[name] = m
    return modules


def load_units(root: Path, modules: dict[str, Module]) -> dict[str, Unit]:
    def js(name):
        path = root / name
        return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else {}

    by_name = {(m, s.name): s for m, mod in modules.items() for s in mod.symbols.values()}
    units = {}
    for e in js("matches.json").get("matches", []):
        if e.get("language") not in ("c", "cpp"):
            continue
        sym = by_name.get((e["module"], e["symbol"]))
        units[e["source"]] = Unit(
            e["source"], e["module"], "c", e["symbol"], e.get("source_symbol", ""),
            sym.address if sym else None, sym.size if sym else 0, 0,
            {k: int(v, 0) if isinstance(v, str) else int(v)
             for k, v in e.get("bindings", {}).items()})
    for e in js("data_matches.json").get("data", []):
        units[e["source"]] = Unit(e["source"], e["module"], "data", address=int(e["start"], 16),
                                  end=int(e["end"], 16),
                                  bss=e.get("section", "").startswith(".bss"),
                                  definitions=DEFINITION_RE.findall(_read(root / e["source"])))
    return units


def place_unsuffixed(u: Unit, obj: elf32.ObjectSymbols) -> str | None:
    """Give a data unit's globals without an address suffix (ov002's gMenuStateTable) their DS addresses: mwcc
    lays a unit's globals out from its section's start in reverse source order. Returns a problem, if any."""
    names = [n for n in u.definitions if obj.defined.get(n) in ("object", "common")]
    if all(SUFFIX_RE.search(n) for n in names):
        return None
    address, found = u.address, {}
    for name in reversed(names):
        size = obj.sizes.get(name, 0)
        m = SUFFIX_RE.search(name)
        address = int(m.group(1), 16) if m else address + 3 & ~3 if size >= 4 else address
        if not m:
            found[name] = address
        address += size
    if address > u.end:
        return f"{u.source}: globals without an address suffix run past the unit's end"
    u.addresses = found
    return None


def map_objects(objects: list[str], sources: set[str]) -> dict[str, str]:
    """source -> object path, matching each object path's tail to a source path."""
    result = {}
    for obj in objects:
        p = obj.replace("\\", "/")
        stem = p[:-2] if p.endswith(".o") else p[:-4] if p.endswith(".obj") else p
        for top in ("/src/", "/eu/"):
            idx = stem.rfind(top)
            while idx >= 0:
                if stem[idx + 1:] in sources:
                    result[stem[idx + 1:]] = obj
                    break
                idx = stem.rfind(top, 0, idx)
            if obj in result.values():
                break
    return result


def host_symbols(libraries: list[Path]) -> set[str]:
    names = set(RESERVED_HOST)
    for lib in libraries:
        names.update(elf32.library_symbols(Path(lib).read_bytes()))
    return names


def resolve(modules: dict[str, Module], units: dict[str, Unit],
            objects: dict[str, elf32.ObjectSymbols], host: set[str],
            port: dict[str, tuple[str, int] | None] | None = None,
            port_wants: dict[str, bool] | None = None) -> Resolution:
    """`port`: names the port's own objects (HAL, runtime) define, each with the
    (module, DS address) it stands for when it replaces a game routine (an
    original-assembly unit, or a C unit the port overrides), else None."""
    res = Resolution()
    port = port or {}
    order = sorted(objects, key=lambda s: (module_order(units[s].module), s))
    for source in order:
        if units[source].kind == "data" and (problem := place_unsuffixed(units[source], objects[source])):
            res.problems.append(problem)
    # a game definition the port replaces yields to it: weakened in its object
    for source in order:
        for name in list(objects[source].defined):
            if name in port:
                res.weaken.setdefault(source, set()).add(name)
                res.overridden.append(f"{source}:{name}")

    # --- definitions ----------------------------------------------------------
    definers: dict[str, list[str]] = defaultdict(list)
    for source in order:
        for name, kind in objects[source].defined.items():
            if kind != "common" and name not in objects[source].weak and name not in port:
                definers[name].append(source)
    final_name: dict[tuple[str, str], str] = {}   # (source, defined name) -> native name

    def rename(source: str, old: str, new: str) -> None:
        if old != new:
            res.renames.setdefault(source, {})[old] = new

    for name, sources in definers.items():
        first_module = units[sources[0]].module
        seen_modules: set[str] = set()
        for source in sources:
            module = units[source].module
            new = name
            if name in host:
                new = f"khr_game_{name}"
                res.host_renamed[f"{source}:{name}"] = new
            if module != first_module:
                new = f"{new}__{module}"
            if module in seen_modules:
                # a second definition in one module is the same DS object (library
                # sources the decomp repeats per function): it yields to the first
                res.weaken.setdefault(source, set()).update({name, new})
            seen_modules.add(module)
            final_name[(source, name)] = new
            rename(source, name, new)
        if len(sources) > 1:
            res.duplicates.append({
                "name": name, "kept": sources[0],
                "renamed": {s: final_name[(s, name)] for s in sources[1:]
                            if units[s].module != first_module},
                "weakened": [s for s in sources[1:] if name in res.weaken.get(s, ())
                             or final_name[(s, name)] in res.weaken.get(s, ())],
                "modules": sorted({units[s].module for s in sources}, key=module_order)})
    defined_final = set(final_name.values())
    for source in order:   # common symbols and weak definitions stay as they are
        for name, kind in objects[source].defined.items():
            if (source, name) not in final_name and name not in port:
                defined_final.add(name)

    defined_final |= set(port)
    canon: dict[tuple[str, int], str] = {}
    for name, where in port.items():
        if where is not None:
            canon.setdefault(where, name)
    for source in order:
        u = units[source]
        defined = objects[source].defined
        if u.kind == "c" and u.address is not None and u.source_symbol in defined:
            canon.setdefault((u.module, u.address), final_name.get((source, u.source_symbol),
                                                                   u.source_symbol))
        for name in defined:
            address = u.address_of(name)
            if address is None:
                continue
            if u.kind == "data" and not (u.address <= address < u.end):
                continue
            if u.kind == "c" and name != u.source_symbol and address != u.address:
                # an extra helper named for another address: only if the module agrees
                if address not in modules[u.module].symbols:
                    continue
            canon.setdefault((u.module, address), final_name.get((source, name), name))

    # data objects by module for interior addresses: (start, size, name)
    data_ranges: dict[str, list[tuple[int, int, str]]] = defaultdict(list)
    for source in order:
        u = units[source]
        if u.kind != "data":
            continue
        for name, kind in objects[source].defined.items():
            address = u.address_of(name)
            if address is not None and kind in ("object", "common"):
                data_ranges[u.module].append((address, objects[source].sizes[name],
                                              final_name.get((source, name), name)))

    def interior(module: str, address: int) -> str | None:
        for start, size, name in data_ranges.get(module, ()):
            if start < address < start + size:
                return f"{name} + {address - start:#x}"
        return None

    # name index for unbound references: name -> [(module, address)]
    index: dict[str, list[tuple[str, int]]] = defaultdict(list)
    for m, mod in modules.items():
        for s in mod.symbols.values():
            index[s.name].append((m, s.address))
    for u in units.values():
        if u.kind == "c" and u.address is not None and u.source_symbol:
            index[u.source_symbol].append((u.module, u.address))

    stub_names: dict[tuple[str, int], str] = {}
    used_names = set(defined_final) | set(host)

    def target_name(owner: str, address: int, called: bool, want: str) -> str:
        """Native name at (owner, address), creating a stub if nothing defines it."""
        mod = modules[owner]
        for a in ((address, address & ~1) if address & 1 else (address,)):
            if (owner, a) in canon:
                return canon[(owner, a)]
        a = address & ~1 if address & 1 and (address & ~1) in mod.symbols else address
        if (owner, a) in stub_names:
            return stub_names[(owner, a)]
        sym = mod.symbols.get(a)
        if sym is None and not called and not want.startswith("func_"):
            inside = interior(owner, a)
            if inside:
                res.interior.append(f"{want} -> {owner}:{inside}")
                return inside
        base = sym.name if sym else (want if not SUFFIX_RE.search(want) else
                                     f"{'func' if called else 'data'}_{owner}_{a:08x}")
        name = base
        if name in host:
            name = f"khr_game_{name}"
        if name in used_names:
            name = f"{name}__{owner}"
        used_names.add(name)
        stub_names[(owner, a)] = name
        if sym is not None:
            kind = "func" if sym.kind == "function" else "data"
            reason = "no C unit" if kind == "func" else "no data unit"
        else:
            kind = "func" if called else "data"
            reason = "no DS symbol at this address"
        size = 0
        if kind == "data":
            size = sym.size if sym and sym.size else 0
            if not size:
                span = mod.span_of(a)
                later = [s for s in mod.symbols if s > a]
                end = min(later) if later else (span[2] if span else a + DATA_STUB_DEFAULT)
                # a DS symbol inside a pointer word is not where the table ends (ov001's
                # controller states at 0x020a02f8 hold "data_ov001_020a0303", a bogus name
                # for byte data elsewhere): go on to the next symbol past that word
                while later and any(site < end < site + 4 for site in mod.relocs):
                    later = [s for s in later if s > end]
                    end = min(later) if later else end
                if span:
                    end = min(end, span[2])
                size = end - a if end > a else DATA_STUB_DEFAULT
            size = max(4, min(size, DATA_STUB_MAX))
        res.stubs[name] = Stub(name, kind, owner, a, size, reason)
        return name

    ranges = {m: mod.range() for m, mod in modules.items()}

    def reloc_modules(text: str) -> list[str]:
        if text == "main":
            return ["arm9"]
        if text in ("itcm", "dtcm"):
            return [text]
        return [f"ov{int(n):03d}" for n in re.findall(r"\d+", text) if text.startswith("overlay")]

    def reloc_hints(u: Unit, candidates: tuple[int, ...]) -> list[str]:
        if u.kind != "c" or u.address is None or not u.size:
            return []
        mod = modules[u.module]
        found = []
        for site in range(u.address, u.address + u.size, 2):
            r = mod.relocs.get(site)
            if r and r[0] in candidates:
                found += reloc_modules(r[1])
        return [m for m in dict.fromkeys(found) if m in modules]

    module_targets: dict[str, dict[int, list[str]]] = {}

    def module_hints(module: str, candidates: tuple[int, ...]) -> list[str]:
        # The relocation list has gaps (ov041's literal in UpdateStageShadowActor): what the
        # rest of the module's references to the same address say, the ones naming the fewest
        # modules first (overlay(35) before overlays(35,38)).
        if module not in module_targets:
            seen = module_targets[module] = defaultdict(list)
            for target, text in modules[module].relocs.values():
                seen[target].append(text)
        texts = {t for c in candidates for t in module_targets[module].get(c, ())}
        found = [m for t in sorted(texts, key=lambda t: (len(reloc_modules(t)), t)) for m in reloc_modules(t)]
        return [m for m in dict.fromkeys(found) if m in modules]

    def coresident(here: str, m: str) -> bool:
        # two overlays whose address ranges overlap are never loaded together:
        # a reference from one cannot mean the other (ov073 calls 0x020bde84,
        # which ov034 and ov039 both hold; ov034 lies over ov073 itself)
        if m == here or not (here.startswith("ov") and m.startswith("ov")):
            return True
        (a, b), (c, d) = ranges[here], ranges[m]
        return b <= c or d <= a

    def mode_fits(m: str, address: int) -> bool:
        # a Thumb address (bit 0) names a Thumb function; an even address of
        # code an ARM one. A name can carry the wrong overlay (ov001 calling
        # func_ov000_02062c64, Thumb, where ov000 has an ARM routine and ov001
        # the Thumb one): the instruction set decides.
        sym = modules[m].symbols.get(address & ~1)
        if sym is None or sym.kind != "function":
            return True
        return sym.thumb == bool(address & 1) if address & 1 or sym.thumb else True

    def owner_of(u: Unit, address: int, called: bool | None = None) -> str | None:
        candidates = (address, address & ~1) if address & 1 else (address,)
        hints = reloc_hints(u, candidates)
        known = lambda m: any((m, c) in canon or c in modules[m].symbols for c in candidates)

        def kind_fits(m: str) -> bool:
            # a call names a function, a load data: among overlays sharing the
            # address, the one whose symbol there is of that kind
            sym = next((modules[m].symbols[c] for c in candidates if c in modules[m].symbols), None)
            return called is None or sym is None or (sym.kind == "function") == called
        def definite(m: str) -> bool:
            # a symbol dsd marks ambiguous (data(any) at a shared address) is a
            # guess; an overlay that really defines the object there wins
            sym = next((modules[m].symbols[c] for c in candidates if c in modules[m].symbols), None)
            return sym is not None and not sym.ambiguous
        if hints:
            hints = [m for m in hints if coresident(u.module, m)] or hints
            good = [m for m in hints if known(m)]
            fitting = [m for m in good if kind_fits(m)]
            sure = [m for m in fitting if definite(m)]
            moded = [m for m in (sure or fitting) if mode_fits(m, address)]
            return (moded or sure or fitting or good or hints)[0]
        prefer = [u.module, "arm9", "itcm", "dtcm"]
        for m in prefer:
            if m in modules and known(m):
                return m
        for m in prefer:
            if m in modules and ranges[m][0] <= address < ranges[m][1]:
                return m
        holders = [m for m, (lo, hi) in ranges.items() if lo <= address < hi]
        if len(holders) > 1:
            holders = [m for m in holders if coresident(u.module, m)] or holders
        if len(holders) > 1 and u.module in modules:
            told = [m for m in module_hints(u.module, candidates) if m in holders]
            if told:
                return told[0]
        if len(holders) > 1:
            # no relocation says (module:none): the one with a symbol of the right kind
            # exactly there, not one where the address falls inside something else
            exact = [m for m in holders if known(m)]
            fitting = [m for m in exact if kind_fits(m) and mode_fits(m, address)]
            if len(fitting or exact) == 1:
                return (fitting or exact)[0]
        if len(holders) == 1:
            return holders[0]
        if holders:
            res.problems.append(f"{u.source}: {address:#010x} lies in several overlays "
                                f"({', '.join(holders)}); took {holders[0]}")
            return holders[0]
        return None

    def dispatch_target(u: Unit, address: int) -> str | None:
        # A call whose DS relocation names several overlays that each hold a
        # function there and can each be loaded beside the caller (ov075 calls
        # 0x020bde84: ov034's or ov039's, whichever menu host is loaded) is
        # bound to a thunk that calls the loaded one at run time.
        if u.module not in modules or not u.module.startswith("ov"):
            return None
        cands = (address, address & ~1) if address & 1 else (address,)
        hints = [m for m in reloc_hints(u, cands) if coresident(u.module, m)]
        if len(hints) < 2 or u.module in hints:
            return None
        funcs = []
        for m in hints:
            sym = next((modules[m].symbols[c] for c in cands if c in modules[m].symbols), None)
            if sym is None or sym.kind != "function":
                return None
            funcs.append(m)
        a = address & ~1
        name = f"khr_dispatch_{a:08x}_" + "_".join(funcs)
        if name not in res.dispatch:
            res.dispatch[name] = (a, [(m, target_name(m, address, True, f"func_{m}_{a:08x}"))
                                      for m in funcs])
        return name

    def note_ambiguous(u: Unit, name: str, target: str) -> None:
        lo, hi = (u.address, u.end or u.address + u.size) if u.address is not None else (0, 0)
        a = u.bindings.get(name)
        if a is None:
            m = SUFFIX_RE.search(name)
            a = int(m.group(1), 16) if m else None
        if a is None or u.module not in modules:
            return
        for site, (to, text) in modules[u.module].relocs.items():
            if lo <= site < hi and to & ~1 == a & ~1 and "," in text:
                held = []
                for m in reloc_modules(text):
                    sym = next((modules[m].symbols[c] for c in (to, to & ~1) if c in modules[m].symbols), None)
                    held.append(f"{m} " + (f"{'thumb ' if sym.thumb else ''}{sym.kind}{'?' if sym.ambiguous else ''} "
                                           f"{canon.get((m, sym.address), sym.name)}" if sym else "nothing"))
                res.ambiguous.append({"source": u.source, "name": name, "address": f"{to:#010x}", "chosen": target,
                                      "held": held, "coresident": [m for m in reloc_modules(text)
                                                                    if coresident(u.module, m)]})
                return

    # --- references ----------------------------------------------------------------
    wanted: dict[str, dict[str, str]] = defaultdict(dict)   # name -> {source: target}
    for source in order:
        u = units[source]
        syms = objects[source]
        for name, called in syms.undefined.items():
            target = None
            if u.kind == "c" and name in u.bindings:
                address = u.bindings[name]
                # an address with the Thumb bit is code even when only taken
                # (a callback stored, not called): bind it as a function
                kind = True if address & 1 else called
                named = NAMED_MODULE_RE.match(name)
                owner = None
                target = dispatch_target(u, address) if kind else None
                if target:
                    wanted[name][source] = target
                    continue
                if named and named.group(1) in modules and \
                        coresident(u.module, named.group(1)) and \
                        any(c in modules[named.group(1)].symbols for c in (address, address & ~1)) and \
                        (mode_fits(named.group(1), address) or
                         not any(mode_fits(m, address) and (address & ~1) in modules[m].symbols
                                 and modules[m].symbols[address & ~1].kind == "function"
                                 for m in modules if m != named.group(1))):
                    owner = named.group(1)   # func_ov001_02064574 names its overlay
                if owner is None and name in definers:
                    # the bound name is a unit's own definition at that address
                    # (an ARM callback taken by name, Camera_CanTrackTarget_020c1ba8,
                    # where other overlays have data): that unit's module
                    # Unless the DS relocations at the call site name another
                    # module: ov073 calls ov039's routine at 0x020bc55c by
                    # ov040's name there (StartCurrentAreaEvents_020bc55c).
                    mods = {units[d].module for d in definers[name]
                            if units[d].address is not None and units[d].address == address & ~1}
                    cands = (address, address & ~1) if address & 1 else (address,)
                    hinted = [m for m in reloc_hints(u, cands)
                              if any(c in modules[m].symbols for c in cands)]
                    mods = {m for m in mods if coresident(u.module, m)}
                    if hinted and not mods & set(hinted):
                        mods = set()
                    if len(mods) == 1:
                        owner = mods.pop()
                        kind = True if units[next(d for d in definers[name]
                                                   if units[d].module == owner)].kind == "c" else kind
                if owner is None:
                    owner = owner_of(u, address, kind)
                if owner is None:
                    target = f"abs_{address:08x}"
                    res.absolutes[target] = address
                else:
                    target = target_name(owner, address, kind, name)
            elif name in definers:
                # unbound but defined: prefer a definer in this module, then the kept one
                choices = definers[name]
                pick = next((s for s in choices if units[s].module == u.module), choices[0])
                target = final_name[(pick, name)]
            elif name in defined_final:
                target = name
            elif name in host:
                res.left_to_host.setdefault(name, []).append(source)
                continue
            else:
                hits = index.get(name, [])
                hit = None
                for m in (u.module, "arm9", "itcm", "dtcm"):
                    hit = next((h for h in hits if h[0] == m), None)
                    if hit:
                        break
                if hit is None and len(set(hits)) == 1:
                    hit = hits[0]
                if hit is None and not hits:
                    m = SUFFIX_RE.search(name)
                    if m:
                        owner = owner_of(u, int(m.group(1), 16))
                        if owner:
                            hit = (owner, int(m.group(1), 16))
                if hit is not None:
                    target = target_name(hit[0], hit[1], called, name)
                else:
                    if hits:
                        res.problems.append(f"{source}: {name} is ambiguous between "
                                            f"{', '.join(sorted({h[0] for h in hits}))}")
                    target = name
                    if name not in res.stubs and name not in defined_final:
                        used_names.add(name)
                        res.stubs[name] = Stub(name, "func" if called else "data", u.module,
                                               None, 0 if called else DATA_STUB_DEFAULT,
                                               "unknown name")
            wanted[name][source] = target
            note_ambiguous(u, name, target)

    # the port's references to game names (HAL C naming a game global or routine)
    for name, called in sorted((port_wants or {}).items()):
        if name in defined_final or name in host or name in wanted:
            continue
        hits = index.get(name, [])
        hit = next((h for m in ("arm9", "itcm", "dtcm") for h in hits if h[0] == m), None)
        if hit is None and len(set(hits)) == 1:
            hit = hits[0]
        if hit is None:
            m = SUFFIX_RE.search(name)
            if m:
                for mod in ("arm9", "itcm", "dtcm"):
                    if int(m.group(1), 16) in modules.get(mod, Module(mod)).symbols:
                        hit = (mod, int(m.group(1), 16))
                        break
        if hit is None:
            res.problems.append(f"port: {name} names nothing in the game")
            continue
        wanted[name]["<port>"] = target_name(hit[0], hit[1], called, name)

    for name, per_source in wanted.items():
        targets = set(per_source.values())
        if targets == {name}:
            continue
        can_alias = (len(targets) == 1 and name not in defined_final and name not in host
                     and name not in res.stubs and name not in res.absolutes)
        if can_alias:
            res.aliases[name] = targets.pop()
            continue
        for source, target in per_source.items():
            if target == name or source == "<port>":
                continue
            if "+" in target:
                # objcopy cannot rename to an expression: give it a name of its own
                alias = "khr_at_" + re.sub(r"\W+", "_", target).strip("_")
                res.aliases.setdefault(alias, target)
                target = alias
            rename(source, name, target)
    for name, address in res.absolutes.items():
        res.aliases[name] = host_storage(address) or f"{address:#010x}"

    # pointers inside data stubs (the ROM fill copies DS addresses): each word the
    # module's relocations name becomes the target's host address, written after
    # the fill; a word that runs past its stub's end (a DS symbol splitting a
    # table) widens the stub's storage to hold it
    def reloc_module(text: str) -> str | None:
        if text == "main":
            return "arm9"
        if text in ("itcm", "dtcm"):
            return text
        nums = re.findall(r"\d+", text)
        return f"ov{int(nums[0]):03d}" if text.startswith("overlay") and len(nums) == 1 else None

    # a stub whose last pointer runs into the next stub (a DS symbol inside a
    # table: ov001's controller states at 0x020a02f8, "split" at 0x020a0303)
    # takes that stub in: one storage, the second name an alias into it
    by_address = {(st.module, st.address): n for n, st in res.stubs.items()
                  if st.kind == "data" and st.address is not None and st.size}
    for name in sorted(res.stubs, key=lambda n: (res.stubs[n].module, res.stubs[n].address or 0)):
        stub = res.stubs.get(name)
        if stub is None or stub.kind != "data" or stub.address is None or not stub.size:
            continue
        relocs = modules[stub.module].relocs
        while True:
            end = stub.address + stub.size
            nxt = by_address.get((stub.module, end))
            if nxt is None or nxt not in res.stubs or not any(
                    end - 4 < site < end for site in relocs):
                break
            other = res.stubs.pop(nxt)
            res.aliases[nxt] = f"{name} + {other.address - stub.address:#x}"
            stub.size = other.address + other.size - stub.address

    for name, stub in sorted(res.stubs.items()):
        if stub.kind != "data" or stub.address is None or not stub.size:
            continue
        mod = modules[stub.module]
        for site in sorted(mod.relocs):
            if not (stub.address <= site < stub.address + stub.size):
                continue
            to, text = mod.relocs[site]
            tm = reloc_module(text)
            target = None
            if tm in modules:
                target = canon.get((tm, to)) or canon.get((tm, to & ~1)) or interior(tm, to)
            if target is None:
                res.problems.append(f"data stub {name}: no target for the pointer at "
                                    f"{site:#010x} ({to:#010x} {text})")
                continue
            res.stub_relocs.append((name, site - stub.address, target))

    # module images: each data unit global becomes an alias into its module's
    # image; an initialised one keeps its object's definition, renamed
    # khr_init_<name>, as the image's initial bytes (copied at start-up and when
    # an overlay loads)
    spans: dict[str, list[int]] = {}
    for u in units.values():
        if u.kind == "data" and u.address is not None and u.end:
            lo, hi = spans.get(u.module, [u.address, u.end])
            spans[u.module] = [min(lo, u.address), max(hi, u.end)]
    for module, (lo, hi) in spans.items():
        if module in FIXED_IMAGES:
            array, base = FIXED_IMAGES[module]
            res.images[module] = (array, base, 0)
        else:
            base = lo & ~31
            res.images[module] = (f"khr_image_{module}", base, (hi - base + 31) & ~31)
    for source in order:
        u = units[source]
        if u.kind != "data" or u.module not in res.images:
            continue
        array, base, _ = res.images[u.module]
        for name, kind in objects[source].defined.items():
            address = u.address_of(name)
            final = final_name.get((source, name), name)
            if address is None or kind not in ("object", "common") or final != name:
                continue
            if not (u.address <= address < u.end):
                continue
            init = kind == "object" and not u.bss
            res.aliases[name] = f"{array} + {address - base:#x}"
            if init:
                rename(source, name, f"khr_init_{name}")
            else:
                # zero storage: the object's copy is not needed; weakened so the
                # image (through the alias) is the one definition
                res.weaken.setdefault(source, set()).add(name)
            res.placed.append((u.module, name, f"khr_init_{name}", address - base,
                               objects[source].sizes.get(name, 0), init))
    return res


def label_stubs(root: Path, modules: dict[str, Module], res: Resolution) -> None:
    """Mark stubs that stand for an original-assembly unit with the decomp's name."""
    path = root / "asm_matches.json"
    if not path.is_file():
        return
    names = {(e["module"], e["symbol"]): e.get("name", "")
             for e in json.loads(path.read_text(encoding="utf-8")).get("matches", [])}
    for stub in res.stubs.values():
        sym = modules[stub.module].symbols.get(stub.address) if stub.address is not None else None
        key = (stub.module, sym.name) if sym else None
        if key in names:
            stub.reason = "original assembly (needs HAL C)"
            stub.label = names[key] if names[key] != sym.name else ""


# --- outputs -------------------------------------------------------------------------

def stubs_c(res: Resolution) -> str:
    out = ["/* Generated by python3 -m tools.gen link. Do not edit. */",
           "/* Functions: log once and abort. Data: zeroed placeholder storage. */",
           '#include "stub_support.h"', ""]
    for name in sorted(res.stubs):
        s = res.stubs[name]
        where = f"0x{s.address:08x}u" if s.address is not None else "0u"
        if s.kind == "func":
            shown = f"{name} ({s.label})" if s.label else name
            out.append(f'void {name}(void) {{ khr_stub_hit("{shown}", "{s.module}", {where}); }}')
        else:
            room = max([s.size] + [off + 4 for n, off, _ in res.stub_relocs if n == name])
            out.append(f"unsigned char {name}[{room}] __attribute__((aligned(32)));")
    # data stubs at a DS address: the runtime fills them from the ROM's module
    # image when the module loads (khr_romfill.c)
    filled = [(n, s) for n, s in sorted(res.stubs.items())
              if s.kind != "func" and s.address is not None and s.size]
    out += ["", "/* Data stubs at DS addresses, filled from the ROM's module image. */",
            "const struct khr_data_stub khr_data_stubs[] = {"]
    out += [f'    {{"{s.module}", 0x{s.address:08x}u, {s.size}u, {n}}},' for n, s in filled]
    out += ["    {0, 0u, 0u, 0}", "};"]
    # pointers in those stubs, written as host addresses after the fill
    out += ["", "/* Pointers in data stubs: host addresses written after the ROM fill. */"]
    for target in sorted({t.split(" + ")[0] for _, _, t in res.stub_relocs} - set(res.stubs)):
        out.append(f"extern char {target}[];")
    out.append("const struct khr_data_reloc khr_data_relocs[] = {")
    for name, off, target in res.stub_relocs:
        base, _, add = target.partition(" + ")
        expr = f"(const char *)(const void *){base}" + (f" + {add}" if add else "")
        out.append(f'    {{"{res.stubs[name].module}", {name}, {off}u, {expr}}},')
    out += ["    {0, 0, 0u, 0}", "};"]
    out += dispatch_c(res)
    return "\n".join(out) + "\n" + placed_c(res)


def dispatch_c(res: Resolution) -> list[str]:
    """Thunks for calls to an address several loadable overlays hold: the one
    loaded most recently is called (khr_overlay_pick in khr_overlay.c). The
    words are passed through as they came (cdecl on x86, AAPCS on ARM: the
    caller pops; up to 12 argument words, the result in the return pair)."""
    if not res.dispatch:
        return []
    args = ", ".join(f"int a{i}" for i in range(12))
    call = ", ".join(f"a{i}" for i in range(12))
    out = ["", "/* Calls to an address several overlays loadable with the caller hold. */",
           "int khr_overlay_pick(const unsigned char *ids, int n, unsigned int address);",
           f"typedef long long (*khr_dispatch_fn)({args});"]
    for target in sorted({t for _, c in res.dispatch.values() for _, t in c}):
        out.append(f"extern void {target}(void);")
    for name, (address, cands) in sorted(res.dispatch.items()):
        ids = ", ".join(str(int(m[2:])) for m, _ in cands)
        fns = ", ".join(f"(khr_dispatch_fn){t}" for _, t in cands)
        out += [f"long long {name}({args})", "{",
                f"    static const unsigned char ids[] = {{{ids}}};",
                f"    static const khr_dispatch_fn fns[] = {{{fns}}};",
                f"    return fns[khr_overlay_pick(ids, {len(cands)}, 0x{address:08x}u)]({call});",
                "}"]
    return out


def placed_c(res: Resolution) -> str:
    """Module images and their start-up copy (khr_module_init)."""
    out = ["", "/* Module images: data units at their DS offsets (link.py, module images). */"]
    for module, (array, base, size) in sorted(res.images.items()):
        if size:
            out.append(f"unsigned char {array}[{size:#x}] __attribute__((aligned(32)));"
                       f"  /* {module}: DS {base:#010x} */")
        else:
            out.append(f"extern unsigned char {array}[];")
    for _, name, init, _, _, has in res.placed:
        if has:
            out.append(f"extern const unsigned char {init}[];")
    out += ["", "static void khr_copy(unsigned char *d, const unsigned char *s, unsigned int n)",
            "{", "    while (n--)", "        *d++ = *s++;", "}", ""]
    by_module: dict[str, list] = defaultdict(list)
    for entry in res.placed:
        by_module[entry[0]].append(entry)
    names = sorted(res.images, key=module_order)
    for module in names:
        array, base, size = res.images[module]
        out.append(f"static void khr_init_module_{module}(void)")
        out.append("{")
        out.append("    unsigned int i;")
        if size:
            out.append(f"    for (i = 0; i < {size:#x}u; i++)")
            out.append(f"        {array}[i] = 0;")
        for _, name, init, off, sz, has in by_module[module]:
            if has and sz:
                out.append(f"    khr_copy({array} + {off:#x}, {init}, {sz}u);  /* {name} */")
            elif not size and sz:   # fixed storage is not cleared as a whole
                out.append(f"    for (i = 0; i < {sz}u; i++) {array}[{off:#x} + i] = 0;"
                           f"  /* {name} */")
        out.append("    (void)i;")
        out.append("}")
    out.append("")
    out.append("/* Re-initialises a module's data image as the DS loads it: initial data")
    out.append(" * copied, the rest zero. Returns 0, or -1 for an unknown module. */")
    out.append("int khr_module_init(const char *module)")
    out.append("{")
    out.append("    const char *a, *b;")
    for module in names:
        out.append(f"    for (a = module, b = \"{module}\"; *a && *a == *b; a++, b++)")
        out.append("        ;")
        out.append(f"    if (*a == 0 && *b == 0) {{ khr_init_module_{module}(); return 0; }}")
    out.append("    return -1;")
    out.append("}")
    out.append("")
    out.append("/* The modules resident from boot: arm9, ITCM, DTCM. */")
    out.append("void khr_placed_init(void)")
    out.append("{")
    for module in ("arm9", "itcm", "dtcm"):
        if module in res.images:
            out.append(f"    khr_init_module_{module}();")
    out.append("}")
    return "\n".join(out) + "\n"


def aliases_ld(res: Resolution) -> str:
    lines = ["/* Generated by python3 -m tools.gen link: names that mean another symbol. */",
             # `image + offset` stays relative to the image's section (else ld makes it absolute,
             # and a relocatable executable, the Vita's, would not move it with the image)
             'LD_FEATURE("SANE_EXPR")']
    # ld evaluates the assignments in order, and an alias naming another alias
    # that comes later would take the object's own (weakened) definition
    # instead, so chains are written out to their final target
    def final(target: str) -> str:
        seen = set()
        while target in res.aliases and target not in seen:
            seen.add(target)
            target = res.aliases[target]
        return target
    lines += [f"{name} = {final(target)};" for name, target in sorted(res.aliases.items())]
    return "\n".join(lines) + "\n"


def report(res: Resolution, units: dict[str, Unit], compiled: int) -> dict:
    stub_funcs = sum(s.kind == "func" for s in res.stubs.values())
    return {
        "units_linked": compiled,
        "stubs": {"functions": stub_funcs, "data": len(res.stubs) - stub_funcs},
        "renamed_objects": len(set(res.renames) | set(res.weaken)),
        "renames": sum(len(v) for v in res.renames.values()),
        "aliases": len(res.aliases),
        "absolutes": len(res.absolutes),
        "duplicates": res.duplicates,
        "host_renamed": res.host_renamed,
        "left_to_host": {k: len(v) for k, v in sorted(res.left_to_host.items())},
        "interior": res.interior,
        "problems": res.problems,
        "ambiguous": res.ambiguous,
        "overridden_by_port": res.overridden,
        "images": {m: {"array": a, "base": f"{b:#010x}", "size": z}
                   for m, (a, b, z) in sorted(res.images.items())},
        "placed": len(res.placed),
        "stub_list": [asdict(s) for _, s in sorted(res.stubs.items())],
    }


def port_names(root: Path, modules: dict[str, Module], units: dict[str, Unit],
               port_objects: list[str]) -> tuple[dict[str, tuple[str, int] | None],
                                                 dict[str, bool]]:
    """Names the port's objects define, each mapped to the game routine it stands
    for: an asm unit's or C unit's `source_symbol` (or dsd name) gives its
    (module, address); other names are the port's own (None)."""
    by_symbol: dict[str, tuple[str, int]] = {}
    for m, mod in modules.items():
        for sym in mod.symbols.values():
            by_symbol.setdefault(sym.name, (m, sym.address))
    for u in units.values():
        if u.kind == "c" and u.address is not None and u.source_symbol:
            by_symbol[u.source_symbol] = (u.module, u.address)
    path = root / "asm_matches.json"
    if path.is_file():
        for e in json.loads(path.read_text(encoding="utf-8")).get("matches", []):
            sym = next((s for s in modules[e["module"]].symbols.values()
                        if s.name == e["symbol"]), None) if e["module"] in modules else None
            if sym and e.get("source_symbol"):
                by_symbol[e["source_symbol"]] = (e["module"], sym.address)
    names: dict[str, tuple[str, int] | None] = {}
    wants: dict[str, bool] = {}
    for obj in port_objects:
        syms = elf32.read(Path(obj).read_bytes())
        for name in syms.defined:
            if name not in syms.weak:
                names[name] = by_symbol.get(name)
                # an entry with no DS symbol (a second entry point of a routine)
                # by the stub's own name, func_<module>_<address>
                m = re.fullmatch(r"func_(arm9|itcm|dtcm|ov\d{3})_([0-9a-f]{8})", name)
                if names[name] is None and m and m.group(1) in modules:
                    names[name] = (m.group(1), int(m.group(2), 16))
        for name, called in syms.undefined.items():
            wants[name] = wants.get(name, False) or called
    # khr_* names are the port's own (some are generated with the stubs)
    return names, {n: c for n, c in wants.items() if n not in names and not n.startswith("khr_")}


def run(root: Path, objects: list[str], out_dir: Path, host_libs: list[Path],
        objcopy: str = "objcopy", port_objects: list[str] | None = None,
        fills: list | None = None) -> dict:
    modules = load_modules(root)
    units = load_units(root, modules)
    for fill in fills or []:   # gap fills stand as the C unit at their address
        sym = next((s for s in modules[fill.module].symbols.values() if s.name == fill.symbol),
                   None)
        if sym is None:
            raise ToolError(f"gap fill: no {fill.symbol} in {fill.module}")
        units[fill.source] = Unit(fill.source, fill.module, "c", fill.symbol, fill.source_symbol,
                                  sym.address, sym.size, 0, dict(fill.bindings))
    mapping = map_objects(objects, set(units))
    unmapped = [o for o in objects if o not in mapping.values()]
    if unmapped:
        raise ToolError(f"objects with no registered source: {unmapped[:5]}")
    syms = {s: elf32.read(Path(o).read_bytes()) for s, o in mapping.items()}
    port, port_wants = port_names(root, modules, units, port_objects or [])
    res = resolve(modules, units, syms, host_symbols(host_libs), port, port_wants)
    label_stubs(root, modules, res)
    out_dir = Path(out_dir)
    renamed_dir = out_dir / "renamed"
    renamed_dir.mkdir(parents=True, exist_ok=True)
    keep = set()
    final_objects = []
    for source in sorted(mapping):
        obj = mapping[source]
        if source in res.renames or source in res.weaken:
            stem = source.replace("/", "__")
            new = renamed_dir / (stem + ".o")
            symfile = renamed_dir / (stem + ".syms")
            weakfile = renamed_dir / (stem + ".weak")
            cmd = [objcopy]
            if res.renames.get(source):
                symfile.write_text("".join(f"{a} {b}\n"
                                           for a, b in sorted(res.renames[source].items())))
                cmd.append(f"--redefine-syms={symfile}")
                keep.add(symfile.name)
            if res.weaken.get(source):
                # objcopy fails without a message on an empty list file
                weakfile.write_text("".join(f"{n}\n" for n in sorted(res.weaken[source])))
                cmd.append(f"--weaken-symbols={weakfile}")
                keep.add(weakfile.name)
            subprocess.run(cmd + [obj, str(new)], check=True)
            keep.add(new.name)
            obj = str(new)
        final_objects.append(obj)
    for stale in renamed_dir.iterdir():
        if stale.name not in keep:
            stale.unlink()
    _write(out_dir / "stubs.c", stubs_c(res))
    _write(out_dir / "aliases.ld", aliases_ld(res))
    _write(out_dir / "objects.rsp", "".join(f'"{o}"\n' for o in final_objects))
    rep = report(res, units, len(mapping))
    _write(out_dir / "link_report.json", json.dumps(rep, indent=1) + "\n")
    # always touched: the executable relinks whenever an object changed, even when
    # the lists above came out the same
    (out_dir / "link.stamp").write_text(f"{len(final_objects)}\n", encoding="utf-8")
    return rep


def _write(path: Path, text: str) -> None:
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")
