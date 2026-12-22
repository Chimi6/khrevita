#!/usr/bin/env python3
"""Which of the game's functions the native build has ever entered (docs/port/coverage.md).

    python3 tools/coverage.py table [BUILD_DIR]              # once per build: BUILD_DIR/link/coverage.txt
    KHR_COVERAGE=<file> build/linux/khrevita ...             # a run marks what it enters (port/host/linux/coverage.c)
    python3 tools/coverage.py report FILE... [--missing N] [--module ovNNN] [--markdown]
    python3 tools/coverage.py merge OUT FILE...

The table lists every function of the ROM's symbol list (arm9, itcm and the overlays) in a fixed order: the address its
native version has in this build (0 when it has none), module, DS address, size in the ROM, name. A mark file holds one
byte per line of the table, so files from different builds of one decomp commit add up. Percentages are given by
function and by ROM code bytes. Standard library only (the table needs nm)."""
import argparse
import json
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from tools.gen import link  # noqa: E402


def functions(root):
    """[(module, address, size, dsd name)] of the ROM, in table order."""
    out = []
    for name, m in link.load_modules(root).items():
        out += [(name, s.address, s.size, s.name) for _, s in sorted(m.symbols.items()) if s.kind == "function"]
    return out


def native_names(root):
    """(module, dsd name) -> the names its native version may have, best first."""
    names = defaultdict(list)
    for e in json.loads((root / "matches.json").read_text())["matches"]:
        names[e["module"], e["symbol"]].append(e.get("source_symbol", e["symbol"]))
    for e in json.loads((REPO / "port" / "gapfill.json").read_text()):
        names[e["module"], e["symbol"]].append(e["source_symbol"])
    for e in json.loads((root / "asm_matches.json").read_text())["matches"]:
        names[e["module"], e["symbol"]].append(e.get("source_symbol", e["symbol"]))
    return names


def build_table(build, root):
    syms = {}
    text = subprocess.run(["nm", str(build / "khrevita")], capture_output=True, text=True, check=True).stdout
    for line in text.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "TtWw":
            syms[p[2]] = int(p[0], 16)
    known = native_names(root)
    rows = []
    for module, address, size, name in functions(root):
        best = 0
        for n in known.get((module, name), []) + [name, "func_%s_%08x" % (module, address)]:
            best = syms.get("%s__%s" % (n, module)) or syms.get("khr_game_" + n) or syms.get(n) or 0
            if best:
                name = n
                break
        rows.append((best, module, address, size, name))
    return rows


def read_table(build):
    rows = []
    for line in (build / "link" / "coverage.txt").read_text().splitlines():
        at, module, address, size, name = line.split()
        rows.append((int(at, 16), module, int(address, 16), int(size, 16), name))
    return rows


def merge(files, n):
    marks = bytearray(n)
    for f in files:
        data = Path(f).read_bytes()
        if len(data) != n:
            sys.exit("%s: %d marks, the table has %d functions (another decomp commit?)" % (f, len(data), n))
        for i, b in enumerate(data):
            if b:
                marks[i] = 1
    return marks


def totals(rows, marks):
    """module -> [functions entered, functions, bytes entered, bytes]"""
    out = {}
    for r, m in zip(rows, marks):
        t = out.setdefault(r[1], [0, 0, 0, 0])
        t[0] += m
        t[1] += 1
        t[2] += r[3] * m
        t[3] += r[3]
    return out


def pct(a, b):
    return "%.1f %%" % (100.0 * a / b) if b else "-"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=str(REPO / "build" / "linux"))
    ap.add_argument("--decomp", default=str(REPO / "external" / "kh-recoded-decomp"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("table")
    p.add_argument("dir", nargs="?")
    p = sub.add_parser("merge")
    p.add_argument("out")
    p.add_argument("files", nargs="+")
    p = sub.add_parser("report")
    p.add_argument("files", nargs="+")
    p.add_argument("--missing", type=int, default=0, metavar="N", help="list the N largest functions never entered")
    p.add_argument("--module", action="append", help="only these modules")
    p.add_argument("--markdown", action="store_true", help="the module table as markdown")
    a = ap.parse_args(argv)
    if a.cmd == "table":
        build = Path(a.dir or a.build)
        rows = build_table(build, Path(a.decomp))
        (build / "link" / "coverage.txt").write_text(
            "".join("%08x %s %08x %x %s\n" % r for r in rows))
        print("%d functions, %d without a native version" % (len(rows), sum(1 for r in rows if not r[0])))
        return 0
    rows = read_table(Path(a.build))
    marks = merge(a.files, len(rows))
    if a.cmd == "merge":
        Path(a.out).write_bytes(marks)
        return 0
    if a.module:
        keep = [i for i, r in enumerate(rows) if r[1] in a.module]
        rows, marks = [rows[i] for i in keep], [marks[i] for i in keep]
    t = totals(rows, marks)
    s = [sum(v[i] for v in t.values()) for i in range(4)]
    print("entered %d of %d functions (%s), %d of %d code bytes (%s)" % (
        s[0], s[1], pct(s[0], s[1]), s[2], s[3], pct(s[2], s[3])))
    order = sorted(t.items(), key=lambda kv: kv[1][2] - kv[1][3])
    if a.markdown:
        print("\n| Module | Functions entered | of | Code bytes entered | of | Bytes not entered |\n|---|---:|---:|---:|---:|---:|")
    for name, v in order:
        if a.markdown:
            print("| %s | %d | %d | %s | %d | %d |" % (name, v[0], v[1], pct(v[2], v[3]), v[3], v[3] - v[2]))
        elif v[2] < v[3]:
            print("%-5s %4d/%-4d functions %8s of %6d bytes, %6d not entered" % (
                name, v[0], v[1], pct(v[2], v[3]), v[3], v[3] - v[2]))
    missing = sorted((r for r, m in zip(rows, marks) if not m), key=lambda r: -r[3])
    for r in missing[:a.missing]:
        print("  %5x %s %08x %s%s" % (r[3], r[1], r[2], r[4], "" if r[0] else "  (no native version)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
