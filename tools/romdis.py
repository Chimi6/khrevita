#!/usr/bin/env python3
"""The ROM's code of one function, for checking what the DS does (docs/port/sanitize.md).

    PYTHONPATH=build/py python3 tools/romdis.py func_ov016_020a34fc [more names or addresses]

Needs capstone (`pip install --target build/py capstone`) and a decomp checkout with the ROM extracted
($KHR_DECOMP_ROM, default ../kh-recoded-decomp). Prints to the terminal only: ROM code is not committed.
"""
import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
EXTRACTED = Path(os.environ.get("KHR_DECOMP_ROM", REPO.parent / "kh-recoded-decomp"))
sys.path.insert(0, str(EXTRACTED / "tools"))
import khrecoded  # noqa: E402,F401  (the checkout with the ROM: abi_rom takes the module already loaded)
sys.path.append(str(REPO / "external" / "kh-recoded-decomp" / "tools"))
import abi_rom  # noqa: E402


def names_of():
    """address, module -> the C name of the unit there."""
    import json
    out = {}
    for m in json.loads((REPO / "external/kh-recoded-decomp/matches.json").read_text())["matches"]:
        if m.get("source_symbol"):
            out[m["symbol"]] = m["source_symbol"]
    return out


def show(modules, cnames, what):
    import capstone
    hits = [(m, f) for m in modules.values() for f in m.functions.values()
            if f.name == what or cnames.get(f.name) == what or f"{f.address:08x}" == what.lower().removeprefix("0x")]
    for mod, f in hits:
        print("== %s %s (%s) 0x%08x size 0x%x %s" % (mod.name, f.name, cnames.get(f.name, "-"), f.address, f.size, f.mode))
        md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB if f.mode == "thumb" else capstone.CS_MODE_ARM)
        md.skipdata = True
        code = mod.data[f.address - mod.base:f.address - mod.base + f.size]
        for i in md.disasm(code, f.address):
            r = mod.relocs.get(i.address)
            note = ""
            if r:
                targets = [modules[n].functions.get(r[1] & ~1) for n in r[2] if n in modules]
                note = " ; %s %s" % ("/".join(r[2]), "/".join(cnames.get(t.name, t.name) if t else "0x%08x" % r[1]
                                                                for t in targets) or "0x%08x" % r[1])
            print("  %08x  %-8s %s%s" % (i.address, i.mnemonic, i.op_str, note))
    if not hits:
        print("no function %s" % what)


if __name__ == "__main__":
    mods, cn = abi_rom.load_modules(), names_of()
    for w in sys.argv[1:]:
        show(mods, cn, w)
