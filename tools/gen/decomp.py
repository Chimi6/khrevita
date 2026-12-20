"""Locate the decomp submodule and read its commit."""

from __future__ import annotations

import subprocess
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT = REPO_ROOT / "external" / "kh-recoded-decomp"
MARKER = Path("config/bk9e/arm9/symbols.txt")


class ToolError(Exception):
    """A user-facing failure: printed without a traceback, exit status 1."""


class DecompNotFound(ToolError):
    def __init__(self, path: Path):
        super().__init__(f"decomp not found: run git submodule update --init ({path})")


def find(root: Path | None = None) -> Path:
    path = Path(root) if root is not None else DEFAULT
    if not (path / MARKER).is_file():
        raise DecompNotFound(path)
    return path.resolve()


def commit(path: Path) -> str:
    """The decomp's checked-out commit (full SHA)."""
    try:
        out = subprocess.run(["git", "-C", str(path), "rev-parse", "HEAD"],
                             capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as exc:
        raise ToolError(f"cannot read the decomp commit in {path}: {exc}") from exc
    return out.stdout.strip()
