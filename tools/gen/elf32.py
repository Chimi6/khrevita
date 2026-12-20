"""Minimal ELF32 little-endian reader: the global symbols of a relocatable object."""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

SHT_SYMTAB, SHT_REL, SHT_RELA, SHT_DYNSYM = 2, 9, 4, 11
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
STB_GLOBAL, STB_WEAK = 1, 2
STT_OBJECT, STT_FUNC = 1, 2
# i386 relocations that mean "called" (anything else is an address taken / data use)
CALL_RELOCS = {2, 4}  # R_386_PC32, R_386_PLT32


class ElfError(Exception):
    pass


@dataclass
class ObjectSymbols:
    defined: dict[str, str] = field(default_factory=dict)   # name -> "func"|"object"|"common"|"other"
    weak: set[str] = field(default_factory=set)
    sizes: dict[str, int] = field(default_factory=dict)
    undefined: dict[str, bool] = field(default_factory=dict)  # name -> called (else data use)


def read(data: bytes, table: int = SHT_SYMTAB) -> ObjectSymbols:
    """Globals of the symbol table of type `table` (SHT_DYNSYM for a shared library)."""
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ElfError("not a little-endian ELF32 file")
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum, _ = struct.unpack_from("<HHH", data, 0x2E)
    sections = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]
    result = ObjectSymbols()
    symtab_index = next((i for i, s in enumerate(sections) if s[1] == table), None)
    if symtab_index is None:
        return result
    symtab = sections[symtab_index]
    strtab = sections[symtab[6]]
    names = []
    globals_ = []
    for i in range(symtab[5] // 16):
        name_off, value, size, info, _, shndx = struct.unpack_from("<IIIBBH", data,
                                                                    symtab[4] + i * 16)
        start = strtab[4] + name_off
        name = data[start:data.index(b"\0", start)].decode()
        names.append(name)
        bind, typ = info >> 4, info & 0xF
        if bind not in (STB_GLOBAL, STB_WEAK) or not name:
            globals_.append(False)
            continue
        globals_.append(True)
        if shndx == SHN_UNDEF:
            result.undefined.setdefault(name, False)
        else:
            kind = ("common" if shndx == SHN_COMMON else "func" if typ == STT_FUNC
                    else "object" if typ == STT_OBJECT else "other")
            result.defined[name] = kind
            result.sizes[name] = size
            if bind == STB_WEAK:
                result.weak.add(name)
    for s in sections:
        if s[1] not in (SHT_REL, SHT_RELA) or s[6] != symtab_index:
            continue
        entsize = 8 if s[1] == SHT_REL else 12
        for j in range(s[5] // entsize):
            _, r_info = struct.unpack_from("<II", data, s[4] + j * entsize)
            sym, typ = r_info >> 8, r_info & 0xFF
            if sym < len(names) and names[sym] in result.undefined and typ in CALL_RELOCS:
                result.undefined[names[sym]] = True
    return result
