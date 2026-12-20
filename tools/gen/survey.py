"""Native compile survey: which game sources compile for 32-bit x86 as they are."""

from __future__ import annotations

import json
import os
import re
import subprocess
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass
from pathlib import Path

from .units import UnitList

FLAGS = ["-m32", "-malign-double", "-fsigned-char", "-fno-strict-aliasing", "-fwrapv",
         "-std=gnu99", "-O2", "-g"]
CATEGORIES = ("ok", "missing-header", "codewarrior-syntax", "layout-check", "type-conflict",
              "other")

ERROR_RE = re.compile(r"^(?P<loc>[^:\n]+:\d+:\d+): (?:fatal )?error: (?P<msg>.*)$", re.M)
ANY_ERROR_RE = re.compile(r"^.*\berror\b.*$", re.M)
CW_SOURCE_RE = re.compile(
    r"\b(?:asm|__asm__?)\s*(?:volatile\s*)?\{|\basm\s+\w[\w\s\*]*\(|#\s*pragma|__declspec"
    r"|__attribute__\s*\(\(\s*section|\b__option\b|\b__sinit|\bAT_ADDRESS\b|\)\s*:\s*0x")
# mwcc also accepts casts and returned structs as lvalues, and a static definition
# after an extern declaration of the same function; gcc rejects all three
CW_MESSAGE_RE = re.compile(r"pragma|section attribute|'asm'|__declspec|inline assembly"
                           r"|lvalue required|static declaration of .* follows non-static")
LAYOUT_RE = re.compile(r"size of array .* is negative|static assertion failed")
TYPE_RE = re.compile(
    r"conflicting types|incompatible|redefinition of|previous (?:declaration|definition)"
    r"|implicit declaration|makes (?:pointer|integer) from|invalid conversion|"
    r"type of formal parameter|redeclared|int-conversion|incompatible-pointer-types"
    r"|implicit-int|return-mismatch")


@dataclass
class Result:
    source: str
    ok: bool
    category: str
    message: str


def classify(stderr: str) -> tuple[str, str]:
    """(category, first error line) from gcc output run with LC_ALL=C."""
    m = ERROR_RE.search(stderr)
    if not m:
        any_error = ANY_ERROR_RE.search(stderr)
        return "other", (any_error.group(0) if any_error else stderr.strip()[:200]).strip()
    msg = m.group("msg")
    line = m.group(0)
    if "No such file or directory" in msg and m.group(0).find("fatal error") >= 0:
        return "missing-header", line
    # gcc prints the offending source line right after the message
    rest = stderr[m.end():].splitlines()
    snippet = rest[1] if len(rest) > 1 and "|" in rest[1] else ""
    if LAYOUT_RE.search(msg):
        return "layout-check", line
    if CW_MESSAGE_RE.search(msg) or CW_SOURCE_RE.search(snippet.split("|", 1)[-1]):
        return "codewarrior-syntax", line
    if TYPE_RE.search(msg):
        return "type-conflict", line
    return "other", line


def compile_unit(decomp: Path, source: str, out_dir: Path) -> Result:
    decomp = Path(decomp).resolve()
    out_dir = Path(out_dir)
    obj = out_dir / (source.replace("/", "__") + ".o")
    obj.parent.mkdir(parents=True, exist_ok=True)
    flags = FLAGS if not source.endswith(".cpp") else [
        "-std=gnu++98" if f == "-std=gnu99" else f for f in FLAGS]
    cmd = ["gcc", *flags, "-c", f"-I{decomp / 'include'}", "-o", str(obj), source]
    # gcc's temporary .s files go next to the object, not to a small tmpfs /tmp
    env = dict(os.environ, LC_ALL="C", TMPDIR=str(obj.parent))
    try:
        proc = subprocess.run(cmd, cwd=decomp, capture_output=True, text=True, env=env,
                              timeout=300)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return Result(source, False, "other", f"error: {exc}")
    if proc.returncode == 0:
        return Result(source, True, "ok", "")
    category, message = classify(proc.stderr)
    return Result(source, False, category, message)


def normalise(message: str) -> str:
    """A message with its location and names stripped, for grouping."""
    msg = re.sub(r"^[^:]+:\d+:\d+: ", "", message)
    msg = re.sub(r"'[^']*'", "'X'", msg)
    msg = re.sub(r"\b\d+\b", "N", msg)
    return msg


def run(decomp: Path, units: UnitList, out_dir: Path, jobs: int | None = None) -> list[Result]:
    module_of = {s: m for m, paths in units.sources.items() for s in paths}
    sources = sorted(module_of)
    out_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="survey-obj-", dir=out_dir) as obj_dir:
        def one(source: str) -> Result:
            result = compile_unit(decomp, source, Path(obj_dir))
            # only pass/fail matters here: drop each object at once to bound disk use
            (Path(obj_dir) / (source.replace("/", "__") + ".o")).unlink(missing_ok=True)
            return result

        with ThreadPoolExecutor(max_workers=jobs or os.cpu_count() or 1) as pool:
            results = list(pool.map(one, sources))
    counts = Counter(r.category for r in results)
    report = {
        "commit": units.commit,
        "flags": FLAGS,
        "counts": {c: counts[c] for c in CATEGORIES if counts[c]},
        "results": [dict(asdict(r), module=module_of[r.source]) for r in results],
    }
    (out_dir / "compile_survey.json").write_text(json.dumps(report, indent=1) + "\n",
                                                 encoding="utf-8")
    return results
