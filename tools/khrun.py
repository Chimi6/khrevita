#!/usr/bin/env python3
"""Run the game headless on a script and read its traces: the shared part of the search tools (tools/sneak.py,
tools/fightsearch.py; docs/port/input_scripts.md "Searching for inputs").

A run starts from a copy of a save file, plays a script (the checked-in script that leads up to the place, added with
the `include` directive, then the candidate's steps) and stops at a given frame (the game exits after its last
dumped frame). A script's `# env` directives are honoured. Runs go through tools/container.sh unless already inside the container. Saves and dumps are game
data: they stay under build/ (gitignored)."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import savedit  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
DEFAULT_ROM = REPO.parent / "Kingdom Hearts - Re-coded (USA) (En,Fr,Es).nds"
WORK = REPO / "build" / "search"


SAVEDIT_RE = re.compile(r"^\s*#\s*savedit\s+(\S.*?)\s*$")
ENV_RE = re.compile(r"^\s*#\s*env\s+(KHR_[A-Z0-9_]+=\S+(?:\s+KHR_[A-Z0-9_]+=\S+)*)\s*$")
INCLUDE_RE = re.compile(r"^\s*include\s+(\S+)")


def script_savedit(path):
    """The arguments of an input script's `# savedit ...` line (tools/savedit.py edit): changes to make to the save
    it starts from, None without one. Included scripts' lines do not count: they start from saves of their own."""
    for line in Path(path).read_text().splitlines():
        m = SAVEDIT_RE.match(line)
        if m:
            return m.group(1).split()
    return None


def prepare_save(script, source, target):
    """Copy a script's starting save to target, with the script's `# savedit` changes made to the copy."""
    edits = script_savedit(script)
    if not edits:
        shutil.copyfile(source, target)
    elif savedit.main(["edit", str(source), str(target), *edits]) != 0:
        raise RuntimeError("%s: its '# savedit' line failed" % script)


def script_env(path):
    """The `# env KHR_X=value ...` directives of an input script and of the scripts it includes, as a dict (the
    including script's win): the switches the script was made with (KHR_CHEAT, KHR_TELEPORT). The game's own
    parser takes them for comments, so whoever runs the script must set them. KHR_TELEPORT lines add up (a list of
    warps); an included script's keep their frames, so do not include one with an offset."""
    own, included = {}, {}

    def add(d, items):
        for k, v in items:
            d[k] = d[k] + "+" + v if k == "KHR_TELEPORT" and k in d else v

    path = Path(path)
    for line in path.read_text().splitlines():
        m = ENV_RE.match(line)
        if m:
            add(own, (kv.split("=", 1) for kv in m.group(1).split()))
        m = INCLUDE_RE.match(line)
        if m:
            inc = Path(m.group(1))
            add(included, script_env(inc if inc.is_absolute() else path.parent / inc).items())
    add(included, own.items())
    return included


def rom_path():
    return Path(os.environ.get("KHR_ROM") or DEFAULT_ROM)


def bounded(cmd, timeout):
    """Run a game command (run in the container already or through tools/container.sh) for at most `timeout` seconds and
    return the finished process; subprocess.TimeoutExpired when time ran out. The clock is a `timeout` beside the game:
    killing the distrobox client on the host, as subprocess's own timeout does, leaves the game running in the container."""
    at = next(i for i, c in enumerate(cmd) if c == "env")
    cmd = [*cmd[:at], "timeout", "-k", "10", str(timeout), *cmd[at:]]
    proc = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True, errors="replace")
    if proc.returncode in (124, 137):
        raise subprocess.TimeoutExpired(cmd, timeout, proc.stdout, proc.stderr)
    return proc


class Run:
    """One finished run: its log, its save file (a path, or None) and parsed traces."""

    def __init__(self, log, save):
        self.log = log
        self.save = save
        self._pos = None

    def lines(self, tag):
        """The trace lines starting with tag (e.g. 'POS', 'STRIKE'), split into fields, with the frame each was
        printed in (POS lines set the frame for the ACT/STG/OBJ lines that follow them)."""
        frame = 0
        out = []
        for line in self.log.splitlines():
            if line.startswith("POS "):
                frame = int(line.split()[1])
            if line.startswith(tag + " "):
                out.append((frame, line.split()))
        return out

    def positions(self):
        """{frame: (x, y, z, upx, upz)} from KHR_TRACE_PLAYER."""
        if self._pos is None:
            self._pos = {}
            for _, p in self.lines("POS"):
                self._pos[int(p[1])] = (float(p[2]), float(p[3]), float(p[4]), float(p[6]), float(p[7]))
        return self._pos

    def last_position(self):
        pos = self.positions()
        if not pos:
            return None, None
        f = max(pos)
        return f, pos[f]


def run(save_in, steps, last_frame, env=None, include=None, binary="build/linux/khrevita", keep_save=False,
        timeout=900):
    """Play `include` (a script path, added with the include directive) and then `steps` (lines in the script
    format) from a copy of save_in, to last_frame. Returns a Run."""
    WORK.mkdir(parents=True, exist_ok=True)
    d = Path(tempfile.mkdtemp(prefix="run_", dir=WORK))
    try:
        script = d / "script.txt"
        text = ""
        if include:
            text += "include %s\n" % Path(include).resolve()
        text += "\n".join(steps) + "\n"
        script.write_text(text)
        sav = d / "run.sav"
        if save_in:
            shutil.copyfile(save_in, sav)
        e = {"KHR_HEADLESS": "1", "KHR_SAVE": str(sav), "KHR_INPUT": "@" + str(script), "KHR_DUMP_DIR": str(d),
             "KHR_DUMP_FRAME": str(last_frame)}
        e.update(script_env(script))
        e.update(env or {})
        cmd = ["env", *["%s=%s" % kv for kv in e.items()], str(REPO / binary), str(rom_path())]
        if not os.environ.get("CONTAINER_ID"):
            cmd = [str(REPO / "tools" / "container.sh"), "run", *cmd]
        proc = bounded(cmd, timeout)
        save = None
        if keep_save and sav.exists():
            save = WORK / ("save_%s.sav" % d.name)
            shutil.copyfile(sav, save)
        return Run(proc.stdout + proc.stderr, save)
    finally:
        shutil.rmtree(d, ignore_errors=True)


def mesh_walls(log):
    """The steep faces of a KHR_DUMP_MESH dump as (x0, z0, x1, z1) boxes."""
    walls = []
    for line in log.splitlines():
        if not line.startswith("MFC "):
            continue
        p = line.split()
        n = list(map(float, p[7:10]))
        v = list(map(float, p[11:]))
        if abs(n[1]) > 0.5:
            continue
        xs, zs = v[0::3], v[2::3]
        walls.append((min(xs), min(zs), max(xs), max(zs)))
    return walls


STEP_RE = re.compile(r"^\s*(\d+)(?:-(\d+))?(?:/(\d+)(?:\*(\d+))?)?[\s:]+([A-Za-z+]+)")


def shift_steps(steps, offset):
    """Script lines moved by offset frames (comments dropped)."""
    out = []
    for s in steps:
        m = STEP_RE.match(s)
        if not m:
            continue
        a = int(m.group(1)) + offset
        b = int(m.group(2) or m.group(1)) + offset
        per = "/%s*%s" % (m.group(3), m.group(4) or 4) if m.group(3) else ""
        out.append("%d-%d%s %s" % (a, b, per, m.group(5)))
    return out
