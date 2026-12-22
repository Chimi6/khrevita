#!/usr/bin/env python3
"""Win every boss and forced fight and see whether the game goes on (docs/port/coverage.md "Fights").

    python3 tools/fights.py --save S [--only behemoth ...] [--markdown] [--jobs N]

Each fight starts where its room script starts it (KHR_GOTO with the story step or event the script looks for: a room
entered at another step lacks the trigger that ends its fight, and the game waits for ever). The run mashes the attack,
warps to the enemies and to the places that go on with the scene, with cheats, and then reads the traces: whether
the fight's end trigger fired, what the story did next (steps set, rooms asked for), whether Sora moved
under the buttons afterwards, and any screen that stayed one colour (tools/blankcheck.py). Not a play-through."""
import argparse
import os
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
HERCULES = "0x3703/16=80"           # his and Cloud's HP: joining sets them (CommitSideResult_020bb114), a jump does not
CLOUD = "0x3713/16=80"

# name: (what, area, room, step, event, end triggers, frames, {bits}, [warps (after frame, x, y, z)])
FIGHTS = {
    "darkside": ("Darkside, three rounds", 100, 6, 14, -1, ["e0b", "e1b", "e2b"], 24000, [], []),
    "guardarmor": ("Guard Armor", 200, 34, 38, -1, ["end_boss"], 26000, [], []),
    "trickmaster1": ("The Trickmaster, first stage", 300, 30, 10, -1, ["end_boss"], 16000, [], []),
    "trickmaster2": ("The Trickmaster, second stage", 300, 31, 14, -1, ["end_boss"], 16000, [], []),
    "trickmaster3": ("The Trickmaster, last stage", 300, 32, 18, -1, ["end_boss"], 16000, [], []),
    "cloud": ("Cloud, Layer 03", 400, 3, 7, -1, ["clo_end"], 16000, [HERCULES], [(4500, -4.5, 0.3, -27)]),
    "cloud2": ("Cloud, Layer 04", 400, 4, 10, -1, ["clo_end"], 16000, [HERCULES],
               [(4500, -11, 0.3, -18.5), (5500, -15.5, 0.3, -12), (6500, -20.5, 0.3, -14), (7500, -20, 0.3, 20)]),
    "cerberus": ("Cerberus, then Hades, Layer 05", 400, 5, 12, -1, ["cer_end", "had_end"], 24000, [HERCULES, CLOUD],
                 [(4500, 0, 6, 28), (6000, 0, 6, 12), (8000, 0, 6, -6)]),
    "rocktitan": ("Rock Titan, Layer 15", 400, 15, 25, -1, ["roc_end"], 16000, [HERCULES, CLOUD],
                  [(4500, 0, 6, 28), (6500, 0, 6, -11)]),
    "behemoth": ("Behemoth, Layer 25", 400, 25, 36, -1, ["beh_end"], 14000, [HERCULES, CLOUD],
                 [(4500, 0, 6, 28), (6500, 0, 6, -11)]),
    "icetitan": ("Ice Titan, Layer 30", 400, 30, 42, -1, ["ice_end"], 16000, [HERCULES, CLOUD],
                 [(4500, 0, 6, 28), (6500, 0, 6, -11)]),
    "fatbandit": ("Agrabah, the Alley", 500, 4, 2, -1, ["btl_end1"], 14000, [], []),
    "jafar": ("Jafar, Lamp Chamber", 500, 10, 18, -1, ["btl_end1"], 16000, [], []),
    "genie": ("Jafar as a genie, Keyhole", 500, 30, 22, -1, ["ev_boss1", "end_boss"], 24000, [], []),
    "entrance": ("Hollow Bastion, Entrance Hall", 600, 7, 3, -1, ["btl_end"], 14000, [], []),
    "crest": ("Hollow Bastion, Great Crest", 600, 13, 13, -1, ["btl_end"], 30000, [], []),
    "pete1": ("Pete, first", 600, 16, 16, -1, ["ed_pet1"], 14000, [], []),
    "pete2": ("Pete, second", 600, 16, 17, -1, ["ed_pet2"], 14000, [], []),
    "riku1": ("Riku, first", 600, 16, 18, -1, ["ed_riku1"], 14000, [], []),
    "riku2": ("Riku, second", 600, 16, 19, -1, ["ed_riku2"], 14000, [], []),
    "riku3": ("Riku, third", 600, 16, 20, -1, ["ed_riku3"], 14000, [], []),
    "rikudata": ("Inside Riku's data", 700, 22, 9, -1, ["btl_end"], 14000, [], []),
    "dragon": ("The Dragon", 700, 24, 11, -1, ["btl_end"], 30000, [], [(5500, 13, 0.3, 0)]),
    "dsi": ("Sora's Heartless, first", 700, 26, 14, -1, ["dead_dsi"], 14000, [], []),
    "so1": ("Sora's Heartless, second", 700, 26, 17, -1, ["dead_so1"], 14000, [], []),
    "so2": ("Sora's Heartless, third", 700, 26, 18, -1, ["dead_so2"], 14000, [], []),
    "so3": ("Sora's Heartless, fourth", 700, 26, 19, -1, ["dead_so3"], 14000, [], []),
    "sha": ("Sora's Heartless, last", 700, 26, 21, -1, ["dead_sha"], 40000, [], []),
    "lift": ("Agrabah, the Gauntlet's lift, three waves", 500, 9, 17, -1, ["ele_btl1", "ele_btl2", "ele_btl3", "ele_end1"],
             20000, [], [(6000, -8.5, 12, -59.5)]),
    "co_islands1": ("Castle Oblivion, Destiny Islands", 800, 1, 2, -1, ["dead_en1"], 12000, ["0x3894/3=1", "0x3888/4=2"], []),
    "co_islands2": ("the same, second wave", 800, 1, 2, -1, ["dead_en2"], 12000, ["0x3894/3=1", "0x3888/4=5"], []),
    "co_tidus": ("the same, Tidus", 800, 1, 2, -1, ["dead_tid"], 12000, ["0x3894/3=1", "0x388c/4=1"], []),
    "co_town1": ("Castle Oblivion, Traverse Town", 800, 2, 4, -1, ["btl_end1"], 12000, ["0x3897/4=1", "0x38b5/3=1"], []),
    "co_town2": ("the same, last", 800, 2, 4, -1, ["btl_end2"], 12000, ["0x3897/4=6"], []),
    "co_hades1": ("Castle Oblivion, Coliseum, first round (30 s; ends on time)", 800, 40, 8, 42, ["t_over1"], 12000, ["0x389e/4=1"], []),
    "co_hades2": ("the same, second round, in 30 s", 800, 40, 8, 44, ["btl_end1", "btl_end2"], 20000, ["0x389e/4=3"], []),
    "co_hades3": ("the same, third round, five waves", 800, 40, 8, 46, ["btl_end3"], 20000, ["0x389e/4=7"], []),
    "co_pete": ("Castle Oblivion, Hollow Bastion", 800, 6, 12, -1, ["btl_end2"], 20000, [], [(9000, 0, 0.3, 10), (9500, 0, 0.3, 2)]),
    "roxas": ("Roxas", 800, 9, 14, -1, ["end_rox"], 16000, [], []),
}


def buttons(first, last, movie):
    turn = ["UP", "LEFT", "DOWN", "RIGHT"]
    return (["%d-%d/40*4 A" % (first, last), "%d-%d/170*4 X" % (first + 1500, last), "%d-%d/110*12 B" % (first + 1555, last)]
            + ["%d-%d/400*4 START" % (first + k, first + movie) for k in (100, 220) if movie]
            + ["%d-%d/960*90 %s" % (first + 1700 + 240 * i, last, k) for i, k in enumerate(turn)])


def run(a, name):
    what, area, room, step, event, ends, frames, bits, warps = FIGHTS[name]
    d = a.out / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    shutil.copyfile(a.save, d / "run.sav")
    last = 2200 + frames + (8000 if area in (100, 600, 800) else 0)    # their opening movies
    (d / "script.txt").write_text("\n".join(["1700-1705 A", "2000-2003 A", "2100-2103 LEFT", "2140-2143 A"]
                                            + buttons(2500, last, 5600 if area in (100, 600) else 2300 if area == 800 else 0 if area == 300 else 900)) + "\n")
    shots = blankcheck.frames_to_dump(2600, last)
    env = {"KHR_HEADLESS": 1, "KHR_INPUT": "@%s" % (d / "script.txt"), "KHR_DUMP_DIR": d, "KHR_CHEAT": "god,strong",
           "KHR_WATCHDOG": a.timeout, "KHR_TRACE_PLAYER": 10, "KHR_TRACE_SCRIPT": 1, "KHR_TRACE_TRIGGERS": 1, "KHR_TRACE_HITS": 1,
           "KHR_GOTO": "2200:%d,0+2400:0,%d,1,%d,%d" % (area, room, step, event),
           "KHR_TELEPORT": "+".join(["%d:%g,%g,%g" % w for w in warps] + ["%d-%d/%d:fight" % (
               (warps[-1][0] if warps else 7400 if area in (100, 600) else 4500 if area == 800 else 3200) + 700, last,
               60 if name.startswith("co_hades") else 150)])}
    if area == 600:     # no Keyblade there
        env["KHR_HIT"] = "9000-%d/%d" % (last, 60 if name == "crest" else 150)
    if bits:
        env["KHR_SETBITS"] = "+".join(("2540:" if area != 400 else "2700:") + b for b in bits)
    env.update(kv.split("=", 1) for kv in a.env)
    pictures, text, code = {}, "", 0
    for i in range(0, len(shots), blankcheck.DUMPS):    # the same run again for every 64 pictures
        shutil.copyfile(a.save, d / "run.sav")
        env.update(KHR_SAVE=d / "run.sav", KHR_DUMP_FRAME=",".join(map(str, shots[i:i + blankcheck.DUMPS])))
        with open(d / "log.txt", "w") as log:
            code = subprocess.run(["env", *["%s=%s" % kv for kv in env.items()], str(REPO / a.binary),
                                   str(khrun.rom_path())], cwd=REPO, stdout=log, stderr=subprocess.STDOUT,
                                  stdin=subprocess.DEVNULL).returncode
        for f in d.glob("frame_*.ppm"):
            if a.keep and not f.stem.endswith("_one"):
                (d / "keep").mkdir(exist_ok=True)
                shutil.copyfile(f, d / "keep" / f.name)
        pictures.update(blankcheck.collect(d))
    text = (d / "log.txt").read_text(errors="replace")
    return judge(name, text, pictures, code)


def judge(name, text, pictures, code):
    ends = FIGHTS[name][5]
    won, after, pos = {}, [], {}
    for line in text.splitlines():
        p = line.split()
        if line.startswith("TRG ") and p[6] == "1" and p[-1] in ends and p[-1] not in won:
            won[p[-1]] = int(p[1])
        elif line.startswith("POS "):
            pos[int(p[1])] = tuple(map(float, p[2:5]))
        elif line.startswith("SCR ") and won:
            v = [int(x, 16) for x in p[5:] if re.fullmatch(r"[0-9a-f]{8}", x)]
            if p[3] == "02:01" and len(v) > 1:
                after.append((int(p[1]), "room %d" % v[1] if v[1] < 1000 else "goes back (%d)" % (v[1] - (1 << 32))))
            elif p[3] == "00:00" and v[:2] == [4, 0x00083300] and len(v) > 3:
                after.append((int(p[1]), "step %d" % v[3]))
            elif p[3] == "02:40":
                after.append((int(p[1]), "a scene"))
    out = {"won": won, "after": [], "blank": blankcheck.stretches(pictures), "code": code, "last": max(pictures, default=0)}
    for f, t in after:
        if not out["after"] or out["after"][-1] != t:
            out["after"].append(t)
    done = max(won.values()) if len(won) == len(ends) else None
    if done:
        late = [pos[f] for f in sorted(pos) if f > done + 300]
        steps = sum(1 for p, q in zip(late, late[1:]) if 0.05 < max(abs(x - y) for x, y in zip(p, q)) < 2)
        out["moves"] = steps
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True, type=Path)
    ap.add_argument("--only", nargs="+", choices=list(FIGHTS), default=list(FIGHTS))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--timeout", type=int, default=240)
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--env", nargs="*", default=[], metavar="KHR_X=VALUE")
    ap.add_argument("--keep", action="store_true", help="keep the pictures (game data) in OUT/<fight>/keep")
    ap.add_argument("--markdown", action="store_true")
    ap.add_argument("--out", type=Path, default=REPO / "build" / "fights")
    a = ap.parse_args()
    if not os.environ.get("CONTAINER_ID"):
        os.execv(REPO / "tools" / "container.sh", [str(REPO / "tools" / "container.sh"), "run", "python3", *sys.argv])
    a.save, a.out = a.save.resolve(), a.out.resolve()
    if a.markdown:
        print("| Fight | Room, step | Won (end trigger, frame) | What followed | Sora moves after |\n|---|---|---|---|---|")
    with ThreadPoolExecutor(a.jobs) as ex:
        for n, r in zip(a.only, ex.map(lambda n: run(a, n), a.only)):
            f = FIGHTS[n]
            won = ", ".join("%s %d" % kv for kv in r["won"].items()) or "no"
            follow = ", ".join(r["after"][:8]) or "-"
            if r["blank"]:
                follow += "; BLANK " + ", ".join("%d-%d %s" % (s, e, blankcheck.colour_name(c)) for s, e, c in r["blank"])
            if r["code"]:
                follow += "; exit %d" % r["code"]
            moves = {None: "-", 0: "no"}.get(r.get("moves"), "yes")
            row = (f[0], "%d:%d, %d" % (f[1], f[2], f[3]), won, follow, moves)
            print("| " + " | ".join(row) + " |" if a.markdown else "%-13s %s" % (n, "\t".join(row[2:])), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
