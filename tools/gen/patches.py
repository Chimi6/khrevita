"""Named build-time patches: unified diffs applied to copies of decomp sources.

A patch lives in `port/patches/<module>/<Name>.patch`. Its first lines, before the
`---` header, are comments (`#`) saying why it exists. The `+++ b/<path>` header
names the decomp source it applies to (`src/...`, or an EU gap fill source under `eu/`,
`port/gapfill.json`). Hunks must apply exactly, with
no fuzz and no offset search beyond the lines the hunk names: a decomp change that
moves the code makes the build fail loudly instead of patching the wrong place.
The submodule is never modified; the patched copy goes to the build directory.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

from .decomp import ToolError

HUNK_RE = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


class PatchError(ToolError):
    pass


@dataclass
class Hunk:
    old_start: int
    old: list[str] = field(default_factory=list)
    new: list[str] = field(default_factory=list)


@dataclass
class Patch:
    name: str
    source: str
    why: str
    hunks: list[Hunk]


def parse(text: str, name: str = "<patch>") -> Patch:
    lines = text.splitlines()
    why = []
    i = 0
    while i < len(lines) and not lines[i].startswith("--- "):
        if lines[i].startswith("#"):
            why.append(lines[i].lstrip("#").strip())
        i += 1
    if i + 1 >= len(lines) or not lines[i + 1].startswith("+++ "):
        raise PatchError(f"{name}: no ---/+++ header")
    target = lines[i + 1][4:].split("\t")[0].strip()
    if target.startswith("b/"):
        target = target[2:]
    path = PurePosixPath(target)
    if path.is_absolute() or ".." in path.parts or path.parts[:1] not in (("src",), ("eu",)):
        raise PatchError(f"{name}: target outside src/ and eu/: {target}")
    hunks: list[Hunk] = []
    i += 2
    while i < len(lines):
        m = HUNK_RE.match(lines[i])
        if not m:
            if lines[i].strip():
                raise PatchError(f"{name}: unexpected line {i + 1}: {lines[i]!r}")
            i += 1
            continue
        hunk = Hunk(int(m.group(1)))
        old_n = int(m.group(2) if m.group(2) is not None else 1)
        new_n = int(m.group(4) if m.group(4) is not None else 1)
        i += 1
        while i < len(lines) and (len(hunk.old) < old_n or len(hunk.new) < new_n):
            line = lines[i]
            if line.startswith("\\"):
                i += 1
                continue
            tag, body = (line[:1], line[1:]) if line else (" ", "")
            if tag == " ":
                hunk.old.append(body)
                hunk.new.append(body)
            elif tag == "-":
                hunk.old.append(body)
            elif tag == "+":
                hunk.new.append(body)
            else:
                raise PatchError(f"{name}: bad hunk line {i + 1}: {line!r}")
            i += 1
        if len(hunk.old) != old_n or len(hunk.new) != new_n:
            raise PatchError(f"{name}: hunk at line {hunk.old_start} is truncated")
        hunks.append(hunk)
    if not hunks:
        raise PatchError(f"{name}: no hunks")
    return Patch(name, str(path), " ".join(why), hunks)


def apply(text: str, patch: Patch) -> str:
    """The patched text; raises PatchError unless every hunk matches where it says."""
    lines = text.split("\n")
    trailing = lines[-1] == ""
    if trailing:
        lines.pop()
    shift = 0
    for hunk in patch.hunks:
        start = hunk.old_start - 1 + shift
        if not hunk.old:
            start += 1  # pure insertion: "-N,0" means after line N
        if lines[start:start + len(hunk.old)] != hunk.old:
            raise PatchError(f"{patch.name}: hunk at line {hunk.old_start} does not match "
                             f"{patch.source}")
        lines[start:start + len(hunk.old)] = hunk.new
        shift += len(hunk.new) - len(hunk.old)
    return "\n".join(lines) + ("\n" if trailing else "")


def load_dir(patch_dir: Path) -> dict[str, Patch]:
    """Patches under patch_dir keyed by the source they apply to (one per source)."""
    result: dict[str, Patch] = {}
    for path in sorted(Path(patch_dir).rglob("*.patch")):
        patch = parse(path.read_text(encoding="utf-8"), str(path))
        patch.name = str(path)
        if patch.source in result:
            raise PatchError(f"two patches for {patch.source}: {result[patch.source].name}, {path}")
        result[patch.source] = patch
    return result


def apply_file(patch_path: Path, decomp_root: Path, out: Path) -> None:
    patch = parse(Path(patch_path).read_text(encoding="utf-8"), str(patch_path))
    source = Path(decomp_root) / patch.source
    text = apply(source.read_text(encoding="utf-8"), patch)
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(out.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(out)
