"""Command line: python3 -m tools.gen [--decomp PATH] [--build DIR] <command>."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from collections import Counter

from . import cmake, datarelocs, decomp, gapfill, gaps, hwaddr, inventory, link, patches, redirect, survey, units

DEFAULT_BUILD = decomp.REPO_ROOT / "build" / "gen"


def cmd_inventory(args) -> None:
    inv = inventory.load(args.decomp)
    total_funcs = total_bytes = 0
    for name, module in inv.modules.items():
        total_funcs += len(module.functions)
        total_bytes += module.code_bytes
        print(f"{name:6} {len(module.functions):6,} functions {module.code_bytes:10,} code bytes")
    kinds = {k: sum(u.kind == k for u in inv.units) for k in ("c", "asm", "data")}
    print(f"units: {kinds['c']:,} c, {kinds['asm']:,} asm, {kinds['data']:,} data")
    print(f"total: {len(inv.modules)} modules, {total_funcs:,} functions, "
          f"{total_bytes:,} code bytes")


def cmd_gaps(args) -> None:
    report = gaps.compute(inventory.load(args.decomp))
    path = gaps.write(report, args.build)
    per_kind, _ = gaps.totals(report)
    print(f"c_bytes {report.c_bytes:,}  asm_bytes {report.asm_bytes:,}  "
          f"code_bytes {report.code_bytes:,}")
    print("gaps: " + ", ".join(f"{k} {v:,}" for k, v in per_kind.items()))
    for unit in report.unknown_units:
        print(f"registered unit names no inventory function: {unit}")
    print(f"wrote {path}")


def cmd_summary(args) -> None:
    root = decomp.find(args.decomp)
    report = gaps.read(args.build, decomp.commit(root))
    per_kind, per_module = gaps.totals(report)
    total = sum(per_kind.values())
    print(f"decomp {report.commit}")
    print(f"C {report.c_bytes:,} / {report.code_bytes:,} code bytes; gaps {total:,}")
    for kind, size in sorted(per_kind.items(), key=lambda kv: -kv[1]):
        print(f"  {kind:12} {size:9,}")
    print(f"{'module':6} {'gap bytes':>10} " + " ".join(f"{k:>12}" for k in gaps.KINDS))
    for name, kinds in sorted(per_module.items(), key=lambda kv: (-sum(kv[1].values()), kv[0])):
        print(f"{name:6} {sum(kinds.values()):10,} "
              + " ".join(f"{kinds[k]:12,}" for k in gaps.KINDS))


def cmd_units(args) -> None:
    inv = inventory.load(args.decomp)
    result = units.build_list(inv)
    path = units.write(result, args.build)
    for module, paths in result.sources.items():
        print(f"{module:6} {len(paths):6,} sources")
    for problem in result.problems:
        print(f"problem: {problem}")
    c = {u.source for u in inv.units if u.kind == "c"}
    every = result.all_sources()
    print(f"wrote {path}")
    print(f"problems: {len(result.problems)}")
    print(f"total: {sum(s in c for s in every):,} function sources, "
          f"{sum(s not in c for s in every):,} data sources, {len(result.sources)} modules")


def cmd_survey(args) -> None:
    inv = inventory.load(args.decomp)
    unit_list = units.build_list(inv)
    results = survey.run(inv.root, unit_list, args.build, args.jobs)
    counts = Counter(r.category for r in results)
    print(f"{len(results):,} sources compiled with gcc {' '.join(survey.FLAGS)}")
    for category in survey.CATEGORIES:
        print(f"  {category:20} {counts[category]:7,}")
    print("most common messages:")
    common = Counter(survey.normalise(r.message) for r in results if not r.ok)
    for message, n in common.most_common(20):
        print(f"  {n:6,}  {message}")
    print(f"wrote {args.build / 'compile_survey.json'}")


def cmd_hwaddr(args) -> None:
    inv = inventory.load(args.decomp)
    unit_list = units.build_list(inv)
    report = hwaddr.scan_tree(inv.root, unit_list.all_sources())
    path = hwaddr.write(report, inv.commit, args.build)
    print("uses per region (distinct addresses):")
    for name, addresses in sorted(report.items(), key=lambda kv: -sum(map(len, kv[1].values()))):
        print(f"  {name:8} {sum(map(len, addresses.values())):7,} ({len(addresses):,})")
    print("most-used addresses:")
    every = [(len(where), address, name) for name, addresses in report.items()
             for address, where in addresses.items()]
    for n, address, name in sorted(every, key=lambda t: (-t[0], t[1]))[:20]:
        print(f"  {address} {name:8} {n:6,}")
    print(f"wrote {path}")


PATCH_DIR = decomp.REPO_ROOT / "port" / "patches"


def cmd_cmake(args) -> None:
    inv = inventory.load(args.decomp)
    unit_list = units.build_list(inv)
    fills = gapfill.load(root=inv.root)
    for fill in fills:   # compiled like game units (docs/port/boot_log.md, gapfill.py)
        unit_list.sources.setdefault(fill.module, []).append(fill.source)
    survey_map = cmake.read_survey(args.survey or args.build / "compile_survey.json")
    literal = redirect.header_literals(inv.root / "include")
    redirect_dir = args.build / "redirect"
    redirect_dir.mkdir(parents=True, exist_ok=True)
    redirect._write(redirect_dir / "macros.json", json.dumps(literal, indent=0, sort_keys=True))
    headers = redirect.overlay_headers(inv.root / "include", redirect_dir / "include", literal)
    # data symbols everywhere; functions too, at their address with the Thumb
    # bit set for Thumb code (their addresses are taken as numbers: the VBlank
    # handler at 0x01ff8000, card tasks such as 0x020099a5)
    all_symbols = {}
    definite: dict[int, list[str]] = {}
    for name, mod in link.load_modules(inv.root).items():
        table = all_symbols[name] = {}
        for a, s in mod.symbols.items():
            if s.kind in ("data", "bss"):
                table[a] = s.name
                if not s.ambiguous:
                    definite.setdefault(a, []).append(s.name)
            elif s.kind == "function":
                table[a | 1 if s.thumb else a] = s.name
    # another overlay's data a unit names by address (ov047 reading ov046's
    # camera manager, 0x020c34e0): only where one module defines it for sure
    all_symbols["_definite"] = {a: n[0] for a, n in definite.items() if len(n) == 1}
    redirect._write(redirect_dir / "symbols.json", json.dumps(
        {m: {f"{a:08x}": n for a, n in sorted(t.items())} for m, t in all_symbols.items()},
        indent=0))
    moved = {s for s in unit_list.all_sources()
             if redirect.needs_rewrite(
                 (inv.root / s).read_text(encoding="utf-8", errors="replace"), literal,
                 redirect.symbol_table(all_symbols, redirect.module_of(s)), "/data/" in s)}
    p = cmake.plan(unit_list, survey_map, patches.load_dir(PATCH_DIR), cxx=args.cxx,
                   redirected=moved)
    if p.missing_patches:
        raise decomp.ToolError("codewarrior-syntax units with no patch in port/patches: "
                               + ", ".join(p.missing_patches))
    path = cmake.write(cmake.render(p, decomp.REPO_ROOT), args.build)
    print(f"{len(p.sources):,} units ({len(p.permissive)} permissive, {len(p.patched)} patched), "
          f"{len(p.skipped)} skipped; {len(p.redirected)} units and {len(headers)} headers "
          f"redirected; wrote {path}")


def cmd_redirect(args) -> None:
    n = redirect.rewrite_file(args.input, args.out, args.macros, args.original, args.data_unit,
                              args.symbols, args.module)
    if n == 0:
        print(f"note: no fixed DS addresses in {args.input}")


def cmd_patch(args) -> None:
    root = decomp.find(args.decomp)
    patches.apply_file(args.patch, root, args.out)


def cmd_link(args) -> None:
    root = decomp.find(args.decomp)
    objects = [line.strip() for line in args.objects.read_text().splitlines() if line.strip()]
    port = []
    if args.port_objects:
        port = [line.strip() for line in args.port_objects.read_text().splitlines()
                if line.strip()]
    rep = link.run(root, objects, args.out, args.host_lib or [], args.objcopy, port,
                   gapfill.load(root=root))
    print(f"linked units {rep['units_linked']:,}; stubs {rep['stubs']['functions']:,} functions, "
          f"{rep['stubs']['data']:,} data; duplicates {len(rep['duplicates'])}; "
          f"aliases {rep['aliases']:,}; renamed objects {rep['renamed_objects']:,}; "
          f"absolutes {rep['absolutes']}; problems {len(rep['problems'])}")


def cmd_datarelocs(args) -> None:
    root = decomp.find(args.decomp)
    objects = [line.strip() for line in args.objects.read_text().splitlines()
               if "/data/" in line]
    checked, suspects = datarelocs.check(root, objects)
    for s in suspects:
        print(f"{s.module} {s.obj} {s.symbol} 0x{s.address:08x} -> {s.target}")
    print(f"{checked:,} data-unit relocations checked; {len(suspects)} with no DS relocation")


COMMANDS = {
    "inventory": (cmd_inventory, "per-module function counts and code bytes"),
    "gaps": (cmd_gaps, "write build/gen/gaps.json: what lacks C, by code bytes"),
    "summary": (cmd_summary, "per-module and per-kind gap totals from gaps.json"),
    "units": (cmd_units, "write build/gen/units.json: C and data sources per module"),
    "survey": (cmd_survey, "compile every unit natively; write build/gen/compile_survey.json"),
    "hwaddr": (cmd_hwaddr, "write build/gen/hwaddr.json: fixed DS addresses used as pointers"),
    "cmake": (cmd_cmake, "write build/gen/game_units.cmake: the native build's file list"),
    "patch": (cmd_patch, "apply one port/patches file to a copy of its decomp source"),
    "redirect": (cmd_redirect, "rewrite one source's fixed DS addresses to KHR_HW()"),
    "link": (cmd_link, "resolve symbols of compiled objects: stubs, aliases, renames"),
    "datarelocs": (cmd_datarelocs, "data-unit pointers with no DS relocation (numbers made addresses)"),
}


def main(argv: list[str] | None = None) -> int:
    # global options are accepted before or after the command
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--decomp", type=Path, default=argparse.SUPPRESS,
                        help="decomp checkout (default external/kh-recoded-decomp)")
    common.add_argument("--build", type=Path, default=argparse.SUPPRESS,
                        help="report directory (default build/gen)")
    parser = argparse.ArgumentParser(prog="python3 -m tools.gen", parents=[common])
    sub = parser.add_subparsers(dest="command", required=True)
    for name, (_, help_text) in COMMANDS.items():
        p = sub.add_parser(name, help=help_text, parents=[common])
        if name == "survey":
            p.add_argument("--jobs", type=int, default=None)
        elif name == "cmake":
            p.add_argument("--survey", type=Path, default=None)
            p.add_argument("--cxx", action="store_true", help="compile the .cpp units too")
        elif name == "patch":
            p.add_argument("patch", type=Path)
            p.add_argument("out", type=Path)
        elif name == "redirect":
            p.add_argument("--macros", type=Path, required=True)
            p.add_argument("--original", default=None)
            p.add_argument("--data-unit", action="store_true")
            p.add_argument("--symbols", type=Path, default=None)
            p.add_argument("--module", default="arm9")
            p.add_argument("input", type=Path)
            p.add_argument("out", type=Path)
        elif name == "datarelocs":
            p.add_argument("--objects", type=Path, required=True,
                           help="the link's object list (build/linux/link/game_objects.txt)")
        elif name == "link":
            p.add_argument("--objects", type=Path, required=True, help="file listing objects")
            p.add_argument("--out", type=Path, required=True)
            p.add_argument("--host-lib", type=Path, action="append")
            p.add_argument("--objcopy", default="objcopy")
            p.add_argument("--port-objects", type=Path, default=None,
                           help="file listing the port's objects (HAL, runtime)")
    args = parser.parse_args(argv)
    args.decomp = getattr(args, "decomp", None)
    args.build = getattr(args, "build", DEFAULT_BUILD)
    try:
        COMMANDS[args.command][0](args)
    except decomp.ToolError as exc:
        print(exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
