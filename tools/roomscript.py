#!/usr/bin/env python3
"""List a room script's commands (docs/port/coverage.md "Fights").

    python3 tools/roomscript.py 500:9

Reads mi/mi/<area> of the ROM and prints one room's script as ScriptVm_RunFrame_02025b18 walks it: offset, module:command (the
numbers KHR_TRACE_SCRIPT prints), operands. bitN/W is a session variable (KHR_SETBITS), an fx32 operand is a decimal number,
"..." a string, @offset a place in the script; 00:05 jumps to its second operand when the expression at its first is false.
Its output is game data: keep it out of the repository."""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import areasweep  # noqa: E402
import khrun  # noqa: E402


def script(area, room):
    data = areasweep.rom_files(khrun.rom_path().read_bytes(), "mi/mi/")[str(area)]
    n = struct.unpack_from("<H", data, 2)[0] & 0x1ff
    base, = struct.unpack_from("<I", data, 12)
    sizes = 16 + (n + 1) // 2 * 4
    for i in range(n):
        if data[sizes + n * 4 + i * 8:][:8].rstrip(b"\0") == b"%d.Z" % room:
            at = base + struct.unpack_from("<H", data, 16 + i * 2)[0] * 0x200
            return areasweep.unpack(data[at:at + (struct.unpack_from("<I", data, sizes + i * 4)[0] & 0x7fffffff)])
    sys.exit("no room %d in area %d" % (room, area))


def operand(pool, kind, v):
    if kind == 1:
        return str(v - (1 << 32) if v >> 31 else v)
    if kind == 4:
        return "bit%#x/%d" % (v & 0xffff, v >> 16)
    if kind == 0x10:
        return "%.2f" % ((v - (1 << 32) if v >> 31 else v) / 4096)
    if kind == 2:
        return '"%s"' % pool[v:v + 80].split(b"\0")[0].decode("latin1")
    return "%x@%x" % (kind, v)


def expression(pool, at):
    """In reverse Polish: opcode 0 pushes an operand, 15 ends, 7 is taken for "equal"."""
    out = []
    while at + 2 <= len(pool) and len(out) < 40:
        op, = struct.unpack_from("<H", pool, at)
        at += 2
        if op == 15:
            break
        if op == 0:
            out.append(operand(pool, *struct.unpack_from("<II", pool, at)))
            at += 8
        else:
            out.append({7: "=="}.get(op, "op%d" % op))
    return " ".join(out)


def events(text):
    """[(name, its bytes)]: the room's own script comes last and has none."""
    n, = struct.unpack_from("<I", text, 0x34)
    at = struct.unpack_from("<%dI" % n, text, 0x38)
    size = struct.unpack_from("<%dI" % n, text, 0x38 + n * 4)
    names, = struct.unpack_from("<I", text, 0x2c)
    first = struct.unpack_from("<%dH" % (n + 1), text, names)[1:]
    return [(text[names + f:].split(b"\0")[0].decode("latin1", "replace") if f else "(room)", text[a:a + s])
            for f, a, s in zip(first, at, size)]


def listing(code):
    pool = code[struct.unpack_from("<I", code)[0]:]
    body, at = code[4:len(code) - len(pool)], 0
    while at + 4 <= len(body):
        module, cmd, size = struct.unpack_from("<BBH", body, at)
        words = struct.unpack_from("<%dI" % max((size & 0x7ff) - 1, 0), body.ljust(at + 0x2000, b"\0"), at + 4)
        if (module, cmd) == (0, 5):
            line = "unless (%s) goto %x" % (expression(pool, words[0]), words[1])
        elif (module, cmd) == (0, 1):
            line = "goto %x" % words[0]
        elif not len(words) % 2:
            line = " ".join(operand(pool, *words[i:i + 2]) for i in range(0, len(words), 2))
        else:
            line = " ".join("%x" % w for w in words)
        yield "%5x %02x:%02x %s" % (at, module, cmd, line)
        at += max(size & 0x7ff, 1) * 4


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("place", help="AREA:ROOM")
    a = ap.parse_args()
    for name, code in events(script(*map(int, a.place.split(":")))):
        print("== %s" % name)
        for line in listing(code):
            print(line)


if __name__ == "__main__":
    main()
