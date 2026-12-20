# Foundation: environment, gap inventory, first native compile — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A reproducible 32-bit Linux build environment, an exact inventory of what the US decomp still lacks (by code bytes, not by registry), and a survey of how much of the game's existing C already compiles natively.

**Architecture:** Python tools under `tools/gen/` read the decomp submodule's configs and registries (no ROM needed) and write JSON reports under `build/gen/` plus short human summaries under `docs/port/`. Compilation runs inside one distrobox container with an i686 GCC. This is the first of several plans; the next ones (filling the gaps in the fork; linking and booting; graphics; sound; files and saves; presentation) build on these tools.

**Tech Stack:** Python 3.11+ (stdlib only, pytest for tests), GCC i686 (`-m32`), distrobox (Fedora toolbox image), SDL2 i686 dev files.

**Spec:** `docs/superpowers/specs/2026-12-20-linux-port-design.md`

## Global Constraints

- Never commit game data: no ROM, extracted files, saves, screenshots or dumps; reports that quote game bytes go in `docs/generated/` (gitignored). Function names, addresses and sizes from the decomp's public configs are not game data.
- No `Co-Authored-By`, `Signed-off-by` or "Generated with" lines in commits or docs. Commit messages: one plain sentence, one logical change.
- Game code is read from `external/kh-recoded-decomp` and never copied into this repo.
- Native compile flags (spec): `-m32 -malign-double -fsigned-char -fno-strict-aliasing -fwrapv`, plus `-std=gnu99 -O2 -g`.
- Vita-ready: 32-bit only, no 64-bit-only assumptions in tools' outputs (addresses as 32-bit unsigned).
- Python tools: stdlib only, run as `python3 -m tools.gen <command>` from the repo root.

## Review Focus

1. Submodule not initialised (empty `external/kh-recoded-decomp`): every `tools.gen` command exits non-zero with "decomp not found: run git submodule update --init", not a traceback. Test in Task 2.
2. Decomp updated after a report was written: reports carry the decomp commit; `gaps` run against a different commit rewrites them, and `summary` refuses a stale report. Test in Task 3.
3. A unit whose `#include` resolves nowhere, or that uses a CodeWarrior-only construct: the compile survey records it as a classified failure and carries on. Test in Task 5.
4. Running outside the container: `tools/check_env.sh` names each missing piece (i686 libc, SDL2 i686, cmake) and exits 1. Test in Task 1.
5. Overlays that share DS addresses: inventory keys every function by (module, name), never by address alone, so two overlays' functions at one address both count. Test in Task 2.

## File structure

- `tools/check_env.sh`: checks the container has what the build needs.
- `tools/container.sh`: creates/enters the distrobox container.
- `tools/gen/__init__.py`, `tools/gen/__main__.py`: CLI dispatch (`inventory`, `gaps`, `summary`, `units`, `survey`, `hwaddr`).
- `tools/gen/decomp.py`: locate the decomp, read its commit.
- `tools/gen/inventory.py`: modules, code ranges, functions, registered units.
- `tools/gen/gaps.py`: code-byte coverage and gap classification.
- `tools/gen/units.py`: the translation-unit list for the native build.
- `tools/gen/survey.py`: native compile survey.
- `tools/gen/hwaddr.py`: fixed DS address uses in game C.
- `tools/tests/`: pytest tests; `tools/tests/fixtures/decomp/`: a miniature decomp tree.
- `docs/port/build.md`, `docs/port/gaps.md`, `docs/port/compile_survey.md`, `docs/port/hwaddr.md`: summaries.

---

### Task 1: Build container and environment check

**Files:**
- Create: `tools/container.sh`, `tools/check_env.sh`, `docs/port/build.md`

**Interfaces:**
- Produces: container name `khrevita`; `tools/check_env.sh` exits 0 and prints `environment OK` when ready.

- [ ] **Step 1: Write `tools/check_env.sh`**: checks, each printing `missing: <thing>` on failure: `gcc -m32` links a C file calling `printf`; `pkg-config --cflags --libs sdl2` succeeds with `PKG_CONFIG_PATH=/usr/lib/pkgconfig` and the result links with `-m32`; `cmake`, `ninja`, `python3` (3.11 or newer) and `pytest` are on PATH. Exit 1 if anything is missing, else print `environment OK`.
- [ ] **Step 2: Run it on the host (outside the container)**
  Run: `tools/check_env.sh; echo $?`
  Expected: at least one `missing:` line and `1`.
- [ ] **Step 3: Write `tools/container.sh`**: `create` makes distrobox `khrevita` from `registry.fedoraproject.org/fedora-toolbox:44` and installs `gcc glibc-devel.i686 libgcc.i686 sdl2-compat-devel.i686 mesa-libGL-devel.i686 pkgconf-pkg-config cmake ninja-build python3 python3-pytest`; `enter` runs `distrobox enter khrevita`; `run <cmd>` runs one command inside. If a package name differs on the image, use the image's equivalent and record it in `docs/port/build.md`.
- [ ] **Step 4: Create the container and check it**
  Run: `tools/container.sh create && tools/container.sh run tools/check_env.sh`
  Expected: `environment OK`.
- [ ] **Step 5: Write `docs/port/build.md`**: container commands, package list, disk use (`podman system df`), and the compile flags from Global Constraints.
- [ ] **Step 6: Commit**: `git add tools/container.sh tools/check_env.sh docs/port/build.md && git commit -m "Build container and environment check"`

### Task 2: Decomp inventory

**Files:**
- Create: `tools/gen/__init__.py`, `tools/gen/__main__.py`, `tools/gen/decomp.py`, `tools/gen/inventory.py`
- Create: `tools/tests/fixtures/decomp/` (see Step 1), `tools/tests/test_inventory.py`

**Interfaces:**
- Produces:
  - `decomp.find(root: Path | None = None) -> Path` (default `external/kh-recoded-decomp`; raises `DecompNotFound` with the message in Review Focus 1); `decomp.commit(path: Path) -> str`.
  - `@dataclass Function(module: str, name: str, address: int, size: int, mode: str)`.
  - `@dataclass Unit(module: str, symbol: str, source: str, kind: str)` with `kind` in `{"c", "asm", "data"}`; data units use `symbol=f"{section}@{start:#010x}"`.
  - `@dataclass Module(name: str, code_ranges: list[tuple[int, int]], functions: dict[str, Function])`.
  - `load(path: Path) -> Inventory` where `Inventory` has `modules: dict[str, Module]`, `units: list[Unit]`, `commit: str`.
- Sources read: `config/bk9e/arm9/{symbols,delinks}.txt` (module `arm9`), `config/bk9e/arm9/{itcm,dtcm}/`, `config/bk9e/arm9/overlays/ovNNN/`; function lines match `^(\S+) kind:function\((arm|thumb),size=0x([0-9a-f]+)\) addr:0x([0-9a-f]+)`, zero-size functions skipped; code ranges are the lines matching `start:0x([0-9a-f]+) end:0x([0-9a-f]+) kind:code`; registries `matches.json` (`matches[]`, `language` c/cpp → `c`), `asm_matches.json` (`matches[]` → `asm`), `data_matches.json` (`data[]` → `data`, fields `module, section, start, end, source`).

- [ ] **Step 1: Build the fixture**: a miniature tree with modules `arm9` (code range 0x02000000-0x02000100; functions `func_02000000` thumb size 0x40, `func_02000040` arm size 0x40) and overlays `ov000` and `ov001` sharing base 0x02100000 (each one function at 0x02100000, sizes 0x20 and 0x30, code ranges ending at 0x02100040); `matches.json` matching `arm9:func_02000000` and `ov000:func_ov000_02100000`; `asm_matches.json` with `arm9:func_02000040`; `data_matches.json` with one `.rodata` entry; a `.git` file or `git init` so `commit()` works.
- [ ] **Step 2: Write the failing tests** in `tools/tests/test_inventory.py`:
  - `test_modules_and_functions`: `load(fixture).modules["arm9"].functions["func_02000040"] == Function("arm9", "func_02000040", 0x02000040, 0x40, "arm")`.
  - `test_shared_overlay_addresses_both_counted`: both `ov000` and `ov001` have a function at `0x02100000`.
  - `test_units_by_kind`: counts `{"c": 2, "asm": 1, "data": 1}`.
  - `test_missing_decomp`: `python3 -m tools.gen inventory --decomp /nonexistent` exits 1 and stderr contains `decomp not found: run git submodule update --init`; no `Traceback`.
- [ ] **Step 3: Run them to see them fail**
  Run: `tools/container.sh run python3 -m pytest tools/tests/test_inventory.py -q`
  Expected: FAIL (module `tools.gen` missing).
- [ ] **Step 4: Implement** `decomp.py`, `inventory.py` and the CLI (`inventory` prints per-module function counts and code bytes; global option `--decomp PATH`).
- [ ] **Step 5: Run the tests**: same command, expected PASS.
- [ ] **Step 6: Check against the real decomp**
  Run: `python3 -m tools.gen inventory | tail -1`
  Expected: totals of 10,359 US functions with code and 1,768,220 analysed code bytes (the decomp's own figures).
- [ ] **Step 7: Commit**: `git add tools/gen tools/tests && git commit -m "Read the decomp's modules, functions and registered units"`

### Task 3: Gap inventory by code bytes

**Files:**
- Create: `tools/gen/gaps.py`, `tools/tests/test_gaps.py`, `docs/port/gaps.md`
- Modify: `tools/gen/__main__.py` (commands `gaps`, `summary`)

**Interfaces:**
- Consumes: `inventory.load`.
- Produces: `gaps.compute(inv: Inventory) -> GapReport`; `GapReport` fields `commit: str`, `c_bytes: int`, `asm_bytes: int`, `gaps: list[Gap]`; `@dataclass Gap(module: str, start: int, end: int, kind: str, functions: list[str])` with `kind` in `{"asm", "unmatched", "unidentified"}`: `asm` = a function covered only by `asm_matches.json`; `unmatched` = an identified function with no unit; `unidentified` = code-range bytes inside no function. Written to `build/gen/gaps.json` (addresses as `"0x%08x"` strings).

- [ ] **Step 1: Write the failing tests**:
  - `test_fixture_gaps`: for the fixture, `arm9` has one `asm` gap 0x02000040-0x02000080 and one `unidentified` gap 0x02000080-0x02000100; `ov001` has one `unmatched` gap 0x02100000-0x02100030 and one `unidentified` gap 0x02100030-0x02100040; `ov000` has `unidentified` 0x02100020-0x02100040.
  - `test_c_bytes`: `c_bytes == 0x40 + 0x20`.
  - `test_stale_report_refused`: write a report, change the fixture's commit, `summary` exits 1 with `report is for decomp <old>, current is <new>: rerun gaps`.
- [ ] **Step 2: Run them to see them fail** (`python3 -m pytest tools/tests/test_gaps.py -q`, expected FAIL).
- [ ] **Step 3: Implement** `compute` (interval arithmetic per module; never merge across modules) and the `gaps`/`summary` commands; `summary` prints per-module and per-kind byte totals, largest first.
- [ ] **Step 4: Run the tests** (expected PASS).
- [ ] **Step 5: Check against the real decomp**
  Run: `python3 -m tools.gen gaps && python3 -m tools.gen summary | head -20`
  Expected: `c_bytes` 1,619,974 (the decomp's verified figure); `ov041` shows at least 60,000 `unidentified` bytes.
- [ ] **Step 6: Write `docs/port/gaps.md`** from the summary: totals per kind, the top 15 modules, the decomp commit, and the command to regenerate.
- [ ] **Step 7: Commit**: `git add tools/gen tools/tests docs/port/gaps.md && git commit -m "Inventory the US gaps by code bytes"`

### Task 4: Translation-unit list

**Files:**
- Create: `tools/gen/units.py`, `tools/tests/test_units.py`
- Modify: `tools/gen/__main__.py` (command `units`)

**Interfaces:**
- Consumes: `inventory.load`.
- Produces: `units.build_list(inv: Inventory) -> UnitList` with `sources: dict[str, list[str]]` (module → decomp-relative C paths, C functions and data, sorted, each path once) and `problems: list[str]`; written to `build/gen/units.json`. `problems` lists: a source registered for two different modules; a registry source path that does not exist; a path outside `src/`.

- [ ] **Step 1: Write the failing tests**: `test_each_source_once` (a path registered twice for one module appears once); `test_missing_source_reported` (fixture entry pointing at a missing file gives a `problems` line containing the path); `test_asm_units_excluded` (`asm` units are not in `sources`: they need HAL C later).
- [ ] **Step 2: Run them to see them fail** (expected FAIL).
- [ ] **Step 3: Implement** `build_list` and the `units` command (prints source counts per module and every problem).
- [ ] **Step 4: Run the tests** (expected PASS).
- [ ] **Step 5: Check against the real decomp**
  Run: `python3 -m tools.gen units | tail -3`
  Expected: about 10,173 function sources plus 1,664 data sources across 108 modules; any problems are listed, not fatal.
- [ ] **Step 6: Commit**: `git add tools/gen tools/tests && git commit -m "List the translation units the native build compiles"`

### Task 5: Native compile survey

**Files:**
- Create: `tools/gen/survey.py`, `tools/tests/test_survey.py`, `docs/port/compile_survey.md`
- Modify: `tools/gen/__main__.py` (command `survey`)

**Interfaces:**
- Consumes: `units.build_list`.
- Produces: `survey.compile_unit(decomp: Path, source: str, out_dir: Path) -> Result` with `@dataclass Result(source: str, ok: bool, category: str, message: str)`; `survey.run(...)` writes `build/gen/compile_survey.json`. Command line: `gcc -m32 -malign-double -fsigned-char -fno-strict-aliasing -fwrapv -std=gnu99 -O2 -g -c -I<decomp>/include -o <obj> <source>`, run from the decomp root, in parallel (`--jobs`, default CPU count). `category`: `ok`, `missing-header`, `codewarrior-syntax` (e.g. `asm {`, `__attribute__((section` variants mwcc accepts, `#pragma` errors), `layout-check` (a failed `typedef char X[cond ? 1 : -1]`), `type-conflict`, `other`; the first error line goes in `message`.

- [ ] **Step 1: Write the failing tests** using small sources in the fixture: a plain function compiles (`ok`); an `#include "nope.h"` gives `missing-header`; `typedef char Check[sizeof(long long) == 4 ? 1 : -1];` gives `layout-check`; `asm { nop }` gives `codewarrior-syntax`. Each returns a `Result`, none raises.
- [ ] **Step 2: Run them to see them fail** (inside the container; expected FAIL).
- [ ] **Step 3: Implement** `compile_unit`, `run` and the `survey` command (prints counts per category and the 20 most common messages).
- [ ] **Step 4: Run the tests** (expected PASS).
- [ ] **Step 5: Survey the real decomp**
  Run: `tools/container.sh run python3 -m tools.gen survey`
  Expected: a report for every unit from Task 4; the run finishes even with failures.
- [ ] **Step 6: Write `docs/port/compile_survey.md`**: counts per category, the most common causes with one example each (function names only), and what each category needs (a later plan's work items). Add the top items to `docs/tech_debt.md`.
- [ ] **Step 7: Commit**: `git add tools/gen tools/tests docs && git commit -m "Survey which game sources compile natively for 32-bit x86"`

### Task 6: Fixed DS address uses

**Files:**
- Create: `tools/gen/hwaddr.py`, `tools/tests/test_hwaddr.py`, `docs/port/hwaddr.md`
- Modify: `tools/gen/__main__.py` (command `hwaddr`)

**Interfaces:**
- Consumes: `units.build_list`.
- Produces: `hwaddr.scan(text: str) -> list[Use]` with `@dataclass Use(address: int, region: str, line: int)`; regions: `io` 0x04000000-0x04ffffff, `shared` 0x027ff000-0x027fffff and 0x02fff000-0x02ffffff, `palette` 0x05000000-0x05ffffff, `vram` 0x06000000-0x06ffffff, `oam` 0x07000000-0x07ffffff, `mainram` other 0x02000000-0x02ffffff literals used as pointers (cast to a pointer type), `itcm` 0x01ff8000-0x01ffffff, `dtcm` 0x027e0000-0x027e3fff. Only literals in a pointer cast or `#define` that is so used count; plain integers do not. `build/gen/hwaddr.json` maps region → address → list of `source:line`.

- [ ] **Step 1: Write the failing tests**: `*(volatile u16 *)0x04000304 = x;` → one `io` use at 0x04000304; `#define LID ((*(volatile u16 *)0x02ffffa8 & 0x8000) >> 15)` → `shared`; `x = 0x04000000;` (no cast) → none; `(u32 *)0x02fffff0` → `shared`; comments are ignored.
- [ ] **Step 2: Run them to see them fail** (expected FAIL).
- [ ] **Step 3: Implement** `scan` and the `hwaddr` command (counts per region, the 20 most-used addresses).
- [ ] **Step 4: Run the tests** (expected PASS).
- [ ] **Step 5: Scan the real decomp and write `docs/port/hwaddr.md`**: counts per region, top addresses, and the redirection each region will need (input to the runtime plan).
  Run: `python3 -m tools.gen hwaddr | head -30`
  Expected: `io` is the largest region (the decomp has well over 1,000 cast I/O uses).
- [ ] **Step 6: Commit**: `git add tools/gen tools/tests docs/port/hwaddr.md && git commit -m "Find the fixed DS addresses the game's C uses"`

### Task 7: Status update

**Files:**
- Modify: `CLAUDE.md` (Status), `README.md` (one line on the tools)

- [ ] **Step 1: Run every test**: `tools/container.sh run python3 -m pytest tools/tests -q`, expected all PASS.
- [ ] **Step 2: Update Status** in `CLAUDE.md` with the totals from `docs/port/gaps.md` and `docs/port/compile_survey.md`, and set Next to "plan 2: fill the US gaps in the fork, in the order boot needs them".
- [ ] **Step 3: Commit and push**: `git add CLAUDE.md README.md && git commit -m "Record the foundation results and the next step" && git push`
