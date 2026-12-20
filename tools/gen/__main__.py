"""Command line: python3 -m tools.gen [--decomp PATH] [--build DIR] <command>."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import decomp, inventory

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


COMMANDS = {
    "inventory": (cmd_inventory, "per-module function counts and code bytes"),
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
