#!/usr/bin/env python3
"""Start the game in area after area and see what breaks (docs/port/coverage.md "Area sweep").

    python3 tools/areasweep.py --save S [--areas 500 600:14,30 ...] [--frames N] [--jobs J] [--out DIR]

Every room script of the ROM's mi/mi folder (or the ones named; --steps: at each step of the story) gets a run of its own: CONTINUE from a copy of
the save, KHR_GOTO to the place, then a fixed mix of buttons (A to talk, choose and attack; the stick round and round;
START twice now and then to leave a movie; X, Y and B), with the cheats on, for --frames frames. The run marks the functions
it enters (KHR_COVERAGE) and dumps a picture every so often. A line per run says how it ended: ok, crash, stub, hang, blank
(--blank), still (Sora never moved in the last 5,000 frames, with a START more or without), or "stayed" when the area never came up. Pictures and saves are game data: under build/ (gitignored)."""
import argparse
import os
import random
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blankcheck  # noqa: E402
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


def unpack(data):
    """The game's LZ10 (the ".Z" files)."""
    size = int.from_bytes(data[1:4], "little")
    out, i = bytearray(), 4
    while len(out) < size:
        flags = data[i]
        i += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if flags & 0x80 >> bit:
                n, back = (data[i] >> 4) + 3, ((data[i] & 15) << 8 | data[i + 1]) + 1
                i += 2
                for _ in range(n):
                    out.append(out[-back])
            else:
                out.append(data[i])
                i += 1
    return bytes(out)


def named(text, bits):
    """The numbers a script sets eight session bits to (a command's operands: type 4, 8 << 16 | bits; type 1, number) or
    compares them with (an expression: the same with the opcode of the second push, a 16-bit 0, between)."""
    import struct
    var = struct.pack("<II", 4, 8 << 16 | bits)
    out, at = set(), text.find(var)
    while at >= 0:
        for skip in (8, 10):
            kind, n = struct.unpack_from("<II", text.ljust(at + 20, b"\0"), at + skip)
            if kind == 1 and n < 256:
                out.add(n)
        at = text.find(var, at + 2)
    return out


def entries(data):
    """{room: (story steps, events its script names)} of a mi/mi file (a P2 container with names)."""
    import struct
    n = struct.unpack_from("<H", data, 2)[0] & 0x1ff
    base, = struct.unpack_from("<I", data, 12)
    sizes = 16 + (n + 1) // 2 * 4
    out = {}
    for i in range(n):
        name = data[sizes + n * 4 + i * 8:][:8].rstrip(b"\0").decode("latin1")
        if not re.fullmatch(r"\d+\.Z", name):
            continue
        at = base + struct.unpack_from("<H", data, 16 + i * 2)[0] * 0x200
        text = unpack(data[at:at + (struct.unpack_from("<I", data, sizes + i * 4)[0] & 0x7fffffff)])
        out[int(name[:-2])] = named(text, 0x3300), named(text, 0x361d)
    return dict(sorted(out.items()))


def places(rom, wanted, steps):
    """[(area, room, step, event)], -1 for a step or event left alone"""
    files = rom_files(rom, "mi/mi/")
    table = {int(k): entries(v) for k, v in files.items() if k.isdigit()}
    out = []
    for w in wanted or [str(a) for a in sorted(table) if a < 899]:
        area, _, which = w.partition(":")
        area = int(area)
        for e in which.split(",") if which else [str(x) for x in table[area]]:
            m = re.fullmatch(r"(\d+)(?:@(\d+))?(?:e(\d+))?", e)
            room = int(m.group(1))
            if m.group(2) or m.group(3) or not steps:
                out.append((area, room, int(m.group(2) or -1), int(m.group(3) or -1)))
                continue
            names, events = table[area][room]
            if len(events) > 2:  # the area's hub: it looks at the event
                out += [(area, room, -1, n) for n in sorted(events)]
            else:
                out += [(area, room, n, -1) for n in sorted({v for s in names for v in (s - 1, s) if v >= 0})]
    return out


def buttons(first, last, style, seed=""):
    """The button mix: ordinary keys that talk, choose, fight and wander; "random" draws them, the same for a seed."""
    if style == "random":
        r = random.Random(seed)
        keys = [k for k, w in dict(A=40, UP=12, LEFT=12, RIGHT=12, X=14, DOWN=10, B=9, Y=6, R=4, L=3).items() for _ in range(w)]
        out, at = ["%d-%d/40*4 A" % (first, first + 1200)], first + 1200
        out += ["%d-%d/400*4 START" % (first + k, first + 1200) for k in (100, 220)]
        while at < last:
            hold = 5 if r.random() < 0.6 else r.randrange(10, 50)
            out.append("%d-%d %s" % (at, at + hold, r.choice(keys)))
            at += hold + r.choice([7, 9, 14, 25])
        return out
    # START in pairs: a movie takes two to leave, and in a battle the second ends the pause
    out = ["%d-%d/400*4 START" % (first + at, first + 5000) for at in (100, 220)]
    if style == "talk":
        return out + ["%d-%d/24*4 A" % (first, last)]
    turn = ["UP", "UP+RIGHT", "RIGHT", "DOWN+RIGHT", "DOWN", "DOWN+LEFT", "LEFT", "UP+LEFT"]
    for i, d in enumerate(turn):
        out.append("%d-%d/960*110 %s" % (first + 400 + i * 120, last, d))
    return out + ["%d-%d/24*4 A" % (first, last), "%d-%d/170*4 X" % (first + 611, last), "%d-%d/130*4 B" % (first + 640, last),
                  "%d-%d/370*4 Y" % (first + 700, last), "%d-%d/1100*4 R" % (first + 730, last)]


def name_of(place):
    return "%d_%d" % place[:2] + ("" if place[2] < 0 else "_%d" % place[2]) + ("" if place[3] < 0 else "_e%d" % place[3])


def still(text, since):
    """Sora stood on one spot from that frame on whatever the buttons did (a warp is no step)."""
    pos = [tuple(map(float, m)) for f, *m in re.findall(r"^POS (\d+) (\S+) (\S+) (\S+)", text, re.M) if int(f) > since]
    return len(pos) > 100 and not any(0.05 < max(abs(x - y) for x, y in zip(p, q)) < 2 for p, q in zip(pos, pos[1:]))


def one(a, place):
    """A START meant for a movie can pause the game, for the rest of the run: when Sora never moves, once more with
    another START after the first ones."""
    r = attempt(a, place, False)
    if r[1] in ("ok", "blank") and r[4]:
        again = attempt(a, place, True)
        if again[1] not in ("ok", "blank") or not again[4]:
            return again[:4]
        return (r[0], "still" if r[1] == "ok" else r[1]) + r[2:4]
    return r[:4]


def attempt(a, place, unpause):
    area, room, step, event = place
    d = a.out / name_of(place)
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    shutil.copyfile(a.save, d / "run.sav")
    end = GOTO_FRAME + a.frames
    (d / "script.txt").write_text("\n".join(CONTINUE + buttons(GOTO_FRAME + 300, end, a.style, name_of(place) + a.seed)
                                            + ["%d-%d START" % (GOTO_FRAME + 1650, GOTO_FRAME + 1654)] * unpause) + "\n")
    shots = [GOTO_FRAME + a.frames * (i + 1) // a.shots for i in range(a.shots)]
    if a.blank:
        shots = blankcheck.frames_to_dump(GOTO_FRAME + 400, end)[-blankcheck.DUMPS:]
    env = {"KHR_HEADLESS": "1", "KHR_SAVE": d / "run.sav", "KHR_INPUT": "@%s" % (d / "script.txt"), "KHR_DUMP_DIR": d,
           "KHR_DUMP_FRAME": ",".join(map(str, shots)), "KHR_CHEAT": "god,strong", "KHR_WATCHDOG": a.timeout,
           "KHR_GOTO": "%d:%d,0+%d:0,%d,1,%d,%d" % (GOTO_FRAME, area, GOTO_FRAME + 200, room, step, event), "KHR_COVERAGE": d / "cov.bin", "KHR_TRACE_OVERLAYS": 1,
           "KHR_TRACE_PLAYER": 10}
    env.update(kv.split("=", 1) for kv in a.env)
    with open(d / "log.txt", "w") as log:
        code = subprocess.run(["env", *["%s=%s" % kv for kv in env.items()], str(REPO / a.binary), str(khrun.rom_path())],
                              cwd=REPO, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
    seen = []
    if a.blank:
        seen = blankcheck.stretches(blankcheck.collect(d))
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
    if state == "ok" and " in room %d\n" % room not in text:
        state = "stayed"
    if seen:
        at_end = seen[-1][1] == shots[-1]
        where += " ".join(["%d-%d %s" % (f, t, blankcheck.colour_name(c)) for f, t, c in seen])
        if state == "ok":
            state = "blank" if at_end else "ok"
    pos = re.findall(r"^POS (\d+) (\S+) (\S+) (\S+)", text, re.M)
    return place, state, where, pos[-1] if pos else None, still(text, end - 5000)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True, type=Path)
    ap.add_argument("--areas", nargs="+", metavar="AREA[:ROOM[@STEP][eEVENT],...]")
    ap.add_argument("--steps", action="store_true", help="each room once for every story step its script names, and the "
                    "step before")
    ap.add_argument("--frames", type=int, default=9000)
    ap.add_argument("--shots", type=int, default=8)
    ap.add_argument("--blank", action="store_true", help="look at a picture every %d frames in place of --shots (none is "
                    "kept) and name the screens that stay one colour for over %d; a run that ends in one is \"blank\""
                    % (blankcheck.STEP, blankcheck.LONGEST))
    ap.add_argument("--style", choices=["mix", "talk", "random"], default="mix")
    ap.add_argument("--seed", default="", help="another draw for --style random")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--timeout", type=int, default=240, help="seconds a run may take (KHR_WATCHDOG)")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--env", nargs="*", default=[], metavar="KHR_X=VALUE")
    ap.add_argument("--out", type=Path, default=REPO / "build" / "sweep")
    a = ap.parse_args()
    if not os.environ.get("CONTAINER_ID"):
        os.execv(REPO / "tools" / "container.sh", [str(REPO / "tools" / "container.sh"), "run", "python3", *sys.argv])
    a.out, a.save = a.out.resolve(), a.save.resolve()
    todo = places(khrun.rom_path().read_bytes(), a.areas, a.steps)
    a.out.mkdir(parents=True, exist_ok=True)
    bad = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for place, state, where, pos in ex.map(lambda p: one(a, p), todo):
            bad += state != "ok"
            print("%s\t%s\t%s\t%s" % (name_of(place), state, "at " + " ".join(pos) if pos else "no field", where), flush=True)
    print("%d places, %d not ok" % (len(todo), bad))
    return 0


if __name__ == "__main__":
    sys.exit(main())
