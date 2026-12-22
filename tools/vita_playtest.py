#!/usr/bin/env python3
"""Run the play-test scripts of tools/playtest.py's CHAIN on a PS Vita, on the fast clock, and compare each one's
save with Linux's byte for byte (docs/port/vita.md "Play tests on the console").

    python3 tools/playtest.py --keep-saves build/vpt/linux          # first: Linux's saves
    python3 tools/vita_playtest.py run                              # the whole chain, scripts already done left out
    python3 tools/vita_playtest.py run awakening islands --again
    python3 tools/vita_playtest.py table                            # what is recorded so far
    python3 tools/vita_playtest.py restore                          # app closed, normal env.txt back, own files gone

Every script starts from Linux's save of the script before it, so one difference does not carry over to the next.
The game draws as for a player (the fast clock has no sound output: underruns say nothing here), but at the DS's width (the view tests follow the projection) and without
in-between pictures. Nothing is dumped. Ctrl-C or SIGTERM stops it at any moment: the app is closed, the normal env.txt
put back and the tool's files on the card removed. The owner's save and settings are never touched.

Results: <out>/results.json, and <script>.sav and <script>.log of each run. All of it is game data: keep it under build/.
"""
import argparse
import ftplib
import io
import json
import re
import signal
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402
import playtest  # noqa: E402
import vita_deploy as vita  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
D = vita.DATA
REMOTE = D + "/playtest"            # the tool's own folder on the card
SETTINGS = b"# play tests (tools/vita_playtest.py)\npower=performance\n"
NORMAL_ENV = (b"# khReVita: optional KEY=VALUE switches (docs/port/vita.md). Empty: a normal hand-played start\n"
              b"# (real clock, render thread, widescreen fields, sound, settings from settings.txt).\n")
FRAME_RE = re.compile(r"frame (\d+)")


class Stop(BaseException):
    """Ctrl-C or SIGTERM."""


def ordered_scripts():
    """The chain in the order it is worth playing: the story, the Avatar Sector, the rest."""
    names = list(playtest.CHAIN)
    story = [n for n in names if n in ("awakening", "islands") or n.startswith("traverse")]
    avatar = [n for n in names if n.startswith("avatar")]
    return story + avatar + [n for n in names if n not in story and n not in avatar]


def script_files(path):
    """An input script and all it includes."""
    out = [path]
    for line in path.read_text().splitlines():
        m = khrun.INCLUDE_RE.match(line)
        if m:
            out += [p for p in script_files(path.parent / m.group(1)) if p not in out]
    return out


def last_frame(name):
    """Where Linux's run ends: its last dumped frame."""
    return max(f for f, _ in playtest.parse_shots((playtest.INPUT_DIR / (name + ".txt")).read_text()))


def differences(a, b):
    """[(offset, length)] of the runs of bytes that differ (gaps under 4 bytes joined), None if the sizes differ."""
    if len(a) != len(b):
        return None
    out = []
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            if out and i - (out[-1][0] + out[-1][1]) < 4:
                out[-1][1] = i + 1 - out[-1][0]
            else:
                out.append([i, 1])
    return [tuple(r) for r in out]


def connect(tries=5):
    for k in range(tries):
        try:
            return vita.ftp()
        except OSError:
            if k == tries - 1:
                raise
            time.sleep(5)


def fetch(f, name, rest=None):
    b = io.BytesIO()
    f.retrbinary("RETR " + name, b.write, rest=rest)
    return b.getvalue()


def store(f, name, data):
    f.storbinary("STOR " + name, io.BytesIO(data))


def listing(f, folder):
    rows = []
    f.retrlines("LIST " + folder, rows.append)
    return [r.split(None, 8)[8] for r in rows if len(r.split(None, 8)) == 9]


def dumps(f):
    return {n for n in listing(f, "ux0:data") if n.startswith("psp2core-")}


def close_app():
    vita.command("quit " + vita.TITLE)
    time.sleep(3)


def restore():
    """The console as a player has it: app closed, normal env.txt, none of the tool's files."""
    close_app()
    f = connect()
    store(f, D + "/env.txt", NORMAL_ENV)
    ok = fetch(f, D + "/env.txt") == NORMAL_ENV
    try:
        for n in listing(f, REMOTE):
            f.delete(REMOTE + "/" + n)
        f.rmd(REMOTE)
    except ftplib.all_errors:
        pass  # not there
    f.quit()
    return ok


def summary(log):
    """What a run's log says: last frame, underruns, the memory at the start of play and at the end, bad lines."""
    r = {"frame": max([int(m) for m in FRAME_RE.findall(log)] or [0])}
    m = re.findall(r"(\d+) underruns \((\d+) in all\)", log)
    played = any(int(n) for n in re.findall(r"sound: (\d+) buffers", log))
    r["underruns"] = int(m[-1][1]) if m and played else None  # None: no sound was put out (the fast clock)
    mem = re.findall(r"heap in use (\d+) KiB of (\d+) KiB arena, vitaGL free (\d+) KiB", log)
    r["memory"] = [list(map(int, mem[len(mem) // 5])), list(map(int, mem[-1]))] if mem else None
    r["bad"] = [ln for ln in log.splitlines() if "khrevita: env " not in ln and re.search(r"fatal|watchdog|stub|GL error|out of memory", ln, re.I)][:10]
    return r


def run_one(name, linux, out, extra, poll=5.0, slowest=8.0):
    """Play one script on the console. Returns its result."""
    src = playtest.CHAIN[name]
    script = playtest.INPUT_DIR / (name + ".txt")
    end = last_frame(name)
    env = {"KHR_FAST": "1", "KHR_WIDE": "0", "KHR_INTERP": "0", "KHR_MODS": "0",
           "KHR_SET_PLAYER_NAME": "",  # as headless runs have it: a new game puts the DS owner's name in the save
           "KHR_SAVE": REMOTE + "/run.sav",
           "KHR_SETTINGS": REMOTE + "/settings.txt", "KHR_INPUT": "@%s/%s.txt" % (REMOTE, name),
           "KHR_EXIT_FRAME": str(end), "KHR_WATCHDOG": "40", "KHR_TRACE_QUIET": "1"}
    env.update(khrun.script_env(script))
    env.update(extra)
    close_app()
    f = connect()
    vita.mkdirs(f, REMOTE)
    before = dumps(f)
    for p in script_files(script):
        store(f, "%s/%s" % (REMOTE, p.name), p.read_bytes())
    store(f, REMOTE + "/settings.txt", SETTINGS)
    try:
        f.delete(REMOTE + "/run.sav")
    except ftplib.all_errors:
        pass
    if src:
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            sav = Path(tmp) / "in.sav"
            khrun.prepare_save(script, linux / (src + ".sav"), sav)
            store(f, REMOTE + "/run.sav", sav.read_bytes())
    store(f, D + "/env.txt", "".join("%s=%s\n" % kv for kv in env.items()).encode())
    store(f, D + "/log.txt", b"")
    f.quit()
    t0 = time.time()
    vita.command("launch " + vita.TITLE)
    # the game closes itself at its last frame; a crash or a hang leaves a log that no longer grows
    log, state, moved = b"", "time out", time.time()
    while time.time() - t0 < 60 + end / slowest:
        time.sleep(poll)
        try:
            f = connect(2)
            # only what is new; all of it when the file is shorter than before (the game started itself again)
            size = f.size(D + "/log.txt")
            new = log + fetch(f, D + "/log.txt", len(log)) if size and size >= len(log) else fetch(f, D + "/log.txt")
            f.quit()
        except ftplib.all_errors:
            continue
        if len(new) != len(log):
            moved = time.time()
        log = new
        if b"khrevita: exit (frame" in log:
            state = "done"
            break
        if b"exit (watchdog)" in log:
            state = "hang"
            break
        if time.time() - moved > 90:
            state = "stopped"
            break
    seconds = time.time() - t0
    close_app()
    f = connect()
    log = fetch(f, D + "/log.txt")
    try:
        save = fetch(f, REMOTE + "/run.sav")
    except ftplib.all_errors:
        save = b""
    new_dumps = sorted(dumps(f) - before)
    f.quit()
    (out / (name + ".log")).write_bytes(log)
    (out / (name + ".sav")).write_bytes(save)
    want = linux / (name + ".sav")
    diff = differences(save, want.read_bytes()) if want.exists() else None
    r = {"state": state, "end": end, "seconds": round(seconds), "crash dumps": new_dumps, "same": diff == [],
         "differences": diff, **summary(log.decode(errors="replace"))}
    return r


def line(name, r):
    return "%-18s %-8s frame %6d of %6d, %5d s (%3.0f a second), save %s, underruns %s, dumps %d%s" % (
        name, r["state"], r["frame"], r["end"], r["seconds"], r["frame"] / max(r["seconds"], 1),
        "same" if r["same"] else "DIFFERS (%s runs of bytes)" % (len(r["differences"]) if r["differences"] else "size"),
        "-" if r["underruns"] is None else r["underruns"], len(r["crash dumps"]), "".join("\n    " + b[:150] for b in r["bad"]))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["run", "table", "restore"])
    ap.add_argument("scripts", nargs="*")
    ap.add_argument("--linux", default="build/vpt/linux", help="Linux's saves (tools/playtest.py --keep-saves)")
    ap.add_argument("--out", default="build/vpt/vita")
    ap.add_argument("--again", action="store_true", help="also the scripts that are done already")
    ap.add_argument("--minutes", type=float, help="start no script after so many minutes")
    ap.add_argument("--env", nargs="+", default=[], metavar="KHR_X=VALUE", help="more switches")
    a = ap.parse_args(argv)
    linux, out = REPO / a.linux, REPO / a.out
    out.mkdir(parents=True, exist_ok=True)
    book = out / "results.json"
    results = json.loads(book.read_text()) if book.exists() else {}
    if a.what == "restore":
        ok = restore()
        print("normal env.txt back" if ok else "env.txt is NOT the normal one")
        return 0 if ok else 1
    if a.what == "table":
        for n in ordered_scripts():
            if n in results:
                print(line(n, results[n]))
        return 0
    unknown = [n for n in a.scripts if n not in playtest.CHAIN]
    if unknown:
        sys.exit("not in the chain: " + " ".join(unknown))

    def stop(*_):
        raise Stop()
    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)
    t0 = time.time()
    code = 0
    try:
        for n in a.scripts or ordered_scripts():
            if n in results and results[n]["state"] == "done" and not a.again:
                continue
            if a.minutes and time.time() - t0 > a.minutes * 60:
                print("time is up")
                break
            if playtest.CHAIN[n] and not (linux / (playtest.CHAIN[n] + ".sav")).exists():
                print("%s: Linux has no save of %s" % (n, playtest.CHAIN[n]))
                continue
            results[n] = run_one(n, linux, out, dict(e.split("=", 1) for e in a.env))
            book.write_text(json.dumps(results, indent=1))
            print(line(n, results[n]), flush=True)
            if results[n]["state"] != "done" or not results[n]["same"]:
                code = 1
    except Stop:
        print("stopped")
        code = 130
    except OSError as e:
        print("the console does not answer: %s" % e)
        code = 3
    finally:
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        try:
            print("normal env.txt back" if restore() else "env.txt is NOT the normal one", flush=True)
        except (OSError, ftplib.Error) as e:
            print("could not put env.txt back (%s): run 'restore' later" % e, flush=True)
    return code


if __name__ == "__main__":
    sys.exit(main())
