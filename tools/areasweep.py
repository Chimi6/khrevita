#!/usr/bin/env python3
"""Start the game in area after area and see what breaks (docs/port/coverage.md "Area sweep").

    python3 tools/areasweep.py --save S [--areas 500 600:14,30 ...] [--frames N] [--jobs J] [--out DIR]

Every (area, entry) script of the ROM's mi/mi folder (or the ones named) gets a run of its own: CONTINUE from a copy of
the save, KHR_GOTO to the place, then a fixed mix of buttons (A to talk, choose and attack; the stick round and round;
START now and then to leave a movie; X, Y and B), with the cheats on, for --frames frames. The run marks the functions
it enters (KHR_COVERAGE) and dumps a picture every so often. A line per run says how it ended: ok, crash, stub, hang, or
"stayed" when the area never came up. Pictures and saves are game data: under build/ (gitignored)."""
import argparse
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402

REPO = khrun.REPO
CONTINUE = ["1700-1705 A", "2000-2003 A", "2100-2103 LEFT", "2140-2143 A"]
GOTO_FRAME = 2200


def rom_files(rom, folder):
    """{name: bytes} of one folder of the ROM's file system."""
    import struct
    fnt, _, fat, _ = struct.unpack_from("<4I", rom, 0x40)
    out = {}

    def walk(d, path):
        at, first, _ = struct.unpack_from("<IHH", rom, fnt + (d & 0xfff) * 8)
        at += fnt
        while rom[at]:
            n = rom[at] & 0x7f
            name = rom[at + 1:at + 1 + n].decode("latin1")
            sub = rom[at] & 0x80
            at += 1 + n
            if sub:
                child, = struct.unpack_from("<H", rom, at)
                at += 2
                walk(child, path + name + "/")
            else:
                if path == folder:
                    a, b = struct.unpack_from("<II", rom, fat + first * 8)
                    out[name] = rom[a:b]
                first += 1
    walk(0xf000, "")
    return out


def entries(data):
    """The script numbers in a mi/mi file (a P2 container with names)."""
    import struct
    n = struct.unpack_from("<H", data, 2)[0] & 0x1ff
    names = 16 + (n + 1) // 2 * 4 + n * 4
    out = [data[names + i * 8:names + i * 8 + 8].rstrip(b"\0").decode("latin1") for i in range(n)]
    return sorted(int(s[:-2]) for s in out if re.fullmatch(r"\d+\.Z", s))


def places(rom, wanted):
    files = rom_files(rom, "mi/mi/")
    table = {int(k): entries(v) for k, v in files.items() if k.isdigit()}
    if not wanted:
        return [(a, e) for a in sorted(table) if a < 899 for e in table[a]]
    out = []
    for w in wanted:
        area, _, which = w.partition(":")
        out += [(int(area), e) for e in ([int(x) for x in which.split(",")] if which else table[int(area)])]
    return out


def buttons(first, last, style):
    """The button mix: ordinary keys that talk, choose, fight and wander."""
    out = ["%d-%d/300*4 START" % (first + 100, first + 2500), "%d-%d/2500*4 START" % (first + 4000, last)]
    if style == "talk":
        return out + ["%d-%d/24*4 A" % (first, last)]
    turn = ["UP", "UP+RIGHT", "RIGHT", "DOWN+RIGHT", "DOWN", "DOWN+LEFT", "LEFT", "UP+LEFT"]
    for i, d in enumerate(turn):
        out.append("%d-%d/960*110 %s" % (first + 400 + i * 120, last, d))
    return out + ["%d-%d/24*4 A" % (first, last), "%d-%d/170*4 X" % (first + 611, last), "%d-%d/130*4 B" % (first + 640, last),
                  "%d-%d/370*4 Y" % (first + 700, last), "%d-%d/1100*4 R" % (first + 730, last)]


def one(a, place):
    area, entry = place
    d = a.out / ("%d_%d" % place)
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    shutil.copyfile(a.save, d / "run.sav")
    end = GOTO_FRAME + a.frames
    (d / "script.txt").write_text("\n".join(CONTINUE + buttons(GOTO_FRAME + 300, end, a.style)) + "\n")
    shots = [GOTO_FRAME + a.frames * (i + 1) // a.shots for i in range(a.shots)]
    env = {"KHR_HEADLESS": "1", "KHR_SAVE": d / "run.sav", "KHR_INPUT": "@%s" % (d / "script.txt"), "KHR_DUMP_DIR": d,
           "KHR_DUMP_FRAME": ",".join(map(str, shots)), "KHR_CHEAT": "god,strong", "KHR_WATCHDOG": a.timeout,
           "KHR_GOTO": "%d:%d,0+%d:0,%d" % (GOTO_FRAME, area, GOTO_FRAME + 200, entry), "KHR_COVERAGE": d / "cov.bin", "KHR_TRACE_OVERLAYS": 1,
           "KHR_TRACE_PLAYER": 60}
    env.update(kv.split("=", 1) for kv in a.env)
    with open(d / "log.txt", "w") as log:
        code = subprocess.run(["env", *["%s=%s" % kv for kv in env.items()], str(REPO / a.binary), str(khrun.rom_path())],
                              cwd=REPO, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
    for f in d.glob("*_one.ppm"):
        f.unlink()
    text = (d / "log.txt").read_text(errors="replace")
    where = ""
    m = re.search(r"STUB reached: (\S+)", text)
    if m:
        state, where = "stub", m.group(1)
    elif "signal 14" in text:
        state = "hang"
    elif code:
        state = "crash"
    else:
        state = "ok" if "GOTO " in text else "stayed"
    if state in ("hang", "crash"):
        where = " ".join(re.findall(r"pc \S+ = (\S+)", text)[:1] + [" < ".join(
            re.findall(r"khrevita\((\w+)\+", text.split("backtrace:")[-1])[2:8])])
    if state == "ok" and " in room " not in text:
        state = "stayed"
    pos = re.findall(r"^POS (\d+) (\S+) (\S+) (\S+)", text, re.M)
    return place, state, where, pos[-1] if pos else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True, type=Path)
    ap.add_argument("--areas", nargs="+", metavar="AREA[:ENTRY,...]")
    ap.add_argument("--frames", type=int, default=9000)
    ap.add_argument("--shots", type=int, default=8)
    ap.add_argument("--style", choices=["mix", "talk"], default="mix")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--timeout", type=int, default=240, help="seconds a run may take (KHR_WATCHDOG)")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--env", nargs="*", default=[], metavar="KHR_X=VALUE")
    ap.add_argument("--out", type=Path, default=REPO / "build" / "sweep")
    a = ap.parse_args()
    if not os.environ.get("CONTAINER_ID"):
        os.execv(REPO / "tools" / "container.sh", [str(REPO / "tools" / "container.sh"), "run", "python3", *sys.argv])
    a.out, a.save = a.out.resolve(), a.save.resolve()
    todo = places(khrun.rom_path().read_bytes(), a.areas)
    a.out.mkdir(parents=True, exist_ok=True)
    bad = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for place, state, where, pos in ex.map(lambda p: one(a, p), todo):
            bad += state != "ok"
            print("%d,%d\t%s\t%s\t%s" % (*place, state, "at " + " ".join(pos) if pos else "no field", where), flush=True)
    print("%d places, %d not ok" % (len(todo), bad))
    return 0


if __name__ == "__main__":
    sys.exit(main())
