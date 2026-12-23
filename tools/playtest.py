#!/usr/bin/env python3
"""Play-test runner and screenshot gallery for khReVita (docs/port/playtest.md).

Runs the scripted headless play tests of tools/input/ in their save chain, dumps the frames named
by `# shot FRAME label` comments in each script, converts them to PNG and writes a click-through
gallery (index.html) under docs/generated/playtest/<YYYY-MM-DD_HHMM>/ (gitignored: the pictures
are game data and are never committed or uploaded).

    python3 tools/playtest.py --rom <rom.nds>            # everything
    python3 tools/playtest.py --rom <rom> --scripts islands --diff --with-a build/linux-a
    python3 tools/playtest.py --rom <rom> --arm              # the armhf build beside the x86 one (docs/port/arm.md)

Standard library only.
"""
import argparse
import base64
import datetime
import html
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
INPUT_DIR = REPO / "tools" / "input"
OUT_ROOT = REPO / "docs" / "generated" / "playtest"
DEFAULT_ROM = REPO.parent / "Kingdom Hearts - Re-coded (USA) (En,Fr,Es).nds"

# name -> script whose final save file it starts from (None: a blank save). Order is display order.
CHAIN = {
    "newgame_to_field": None,
    "field_walk": None,
    "first_battle": None,
    "awakening": None,
    "continue_awakening": "awakening",
    "islands": "awakening",
    "traverse": "islands",
    "traverse2": "traverse",
    "traverse3": "traverse2",
    "traverse4": "traverse3",
    "traverse5": "traverse4",
    "traverse6": "traverse5",
    "traverse7": "traverse6",
    "traverse8": "traverse7",
    "traverse9": "traverse8",
    "traverse10": "traverse9",
    "traverse11": "traverse10",
    "fair1": "traverse10",
    "fair2": "fair1",
    "fair3": "fair2",
    "fair4": "fair3",
    "fair5": "fair4",
    "fair6": "fair5",
    "fair7": "fair6",
    "fair8": "fair7",
    "fair9": "fair8",
    "fair10": "fair9",
    "fair11": "fair10",
    "fair12": "fair11",
    "fair13": "fair12",
    "fair14": "fair13",
    "fair15": "fair13",
    "fair16": "fair15",
    "fair17": "fair16",
    "fair18": "fair17",
    "fair19": "fair18",
    "fair20": "fair19",
    "traverse12": "traverse11",
    "traverse13": "traverse12",
    "traverse14": "traverse13",
    "traverse15": "traverse14",
    "traverse16": "traverse15",
    "traverse17": "traverse16",
    "traverse18": "traverse16",
    "traverse19": "traverse18",
    "traverse20": "traverse19",
    "traverse21": "traverse20",
    "traverse22": "traverse21",
    "traverse23": "traverse22",
    "traverse24": "traverse23",
    "traverse25": "traverse24",
    "traverse26": "traverse25",
    "traverse27": "traverse26",
    "traverse28": "traverse27",
    "fair21": "traverse28",
    "traverse29": "traverse28",
    "traverse30": "traverse29",
    "traverse31": "traverse30",
    "traverse32": "traverse31",
    "traverse33": "traverse32",
    "traverse34": "traverse33",
    "traverse35": "traverse34",
    "traverse36": "traverse35",
    "traverse37": "traverse36",
    "traverse38": "traverse37",
    "traverse39": "traverse38",
    "traverse40": "traverse39",
    "traverse41": "traverse40",
    "traverse42": "traverse41",
    "traverse43": "traverse42",
    "traverse44": "traverse43",
    "traverse45": "traverse44",
    "traverse46": "traverse45",
    "traverse47": "traverse46",
    "traverse48": "traverse47",
    "traverse49": "traverse48",
    "traverse50": "traverse49",
    "matrix1": "traverse50",
    "shop1": "matrix1",
    "quest1": "shop1",
    "score1": "quest1",
    "gameover1": "quest1",
    "score2": "sector1",
    "score3": "sector1",
    "score4": "score3",
    "pit1": "traverse27",
    "gauntlet1": "traverse27",
    "gauntlet2": "traverse27",
    "sector1": "quest1",
    "deck1": "quest1",
    "olympus3": "sector1",
    "olympus4": "olympus3",
    "quest2": "olympus4",
    "olympus5": "olympus4",
    "olympus6": "olympus5",
    "olympus7": "olympus6",
    "olympus8": "olympus7",
    "olympus9": "olympus8",
    "score5": "olympus9",
    "quest3": "score5",
    "quest4": "quest3",
    "quest5": "quest4",
    "quest6": "quest5",
    "quest7": "quest6",
    "quest8": "quest7",
    "quest9": "quest8",
    "quest10": "quest9",
    "quest11": "quest10",
    "quest12": "quest11",
    "quest13": "quest12",
    "quest14": "quest13",
    "quest15": "quest14",
    "quest16": "quest15",
    "avatar1": "awakening",
    "avatar2": "awakening",
    "avatar3": "avatar2",
    "avatar4": "awakening",
    "avatar5": "awakening",
    "avatar6": "awakening",
    "avatar7": "awakening",
    "avatar8": "awakening",
    "avatar9": "awakening",
    "avatar10": "awakening",
    "reports1": "traverse16",
    "menus1": "traverse16",
    "theater1": "traverse16",
    "finish1": "traverse16",
    "finish2": "traverse16",
    "finish3": "traverse16",
    "finish4": "traverse16",
    "agrabah1": "traverse16",
    "agrabah2": "traverse16",
    "agrabah3": "traverse16",
    "agrabah4": "traverse16",
    "agrabah5": "traverse16",
    "bastion1": "traverse16",
    "bastion2": "traverse16",
    "riku1": "traverse16",
    "oblivion1": "traverse16",
    "oblivion2": "traverse16",
    "oblivion3": "traverse16",
    "oblivion4": "traverse16",
    "olympus1": "traverse16",
    "olympus2": "traverse16",
    "ending1": "traverse16",
}

MAX_DUMPS = 64  # KHR_DUMP_FRAME holds at most 64 frames (DUMP_MAX, port/render/khr_display.c)

SHOT_RE = re.compile(r"^\s*#\s*shot\s+(\d+)\s+(.+?)\s*$")
CHECK_RE = re.compile(r"3D check frame (\d+): (\d+) of (\d+) pixels differ, (\d+) by more")
CHECK2D_RE = re.compile(r"2D check frame (\d+) engine ([AB]): (\d+) of (\d+) pixels differ \(largest (\d+) of 255\)")


# ---------------------------------------------------------------- scripts

def parse_shots(text):
    """The `# shot FRAME label` directives of an input script, in file order: [(frame, label)]."""
    shots = []
    for line in text.splitlines():
        m = SHOT_RE.match(line)
        if m:
            shots.append((int(m.group(1)), m.group(2)))
    return shots


def resolve_scripts(names):
    """Selected scripts plus the ones whose saves they need, in chain order."""
    wanted = set(names)
    for n in list(wanted):
        while CHAIN[n]:
            n = CHAIN[n]
            wanted.add(n)
    return [n for n in CHAIN if n in wanted]


# ---------------------------------------------------------------- images

def read_ppm(data):
    """(width, height, rgb bytes) of a binary P6 PPM."""
    parts = []
    pos = 0
    while len(parts) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos)
            continue
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        parts.append(data[start:pos])
    pos += 1
    if parts[0] != b"P6" or int(parts[3]) != 255:
        raise ValueError("not an 8-bit P6 PPM")
    w, h = int(parts[1]), int(parts[2])
    rgb = data[pos:pos + w * h * 3]
    if len(rgb) != w * h * 3:
        raise ValueError("short PPM")
    return w, h, rgb


def _chunk(tag, body):
    return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)


def write_png(w, h, rgb):
    """An 8-bit RGB PNG with filter 0 on every row."""
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + _chunk(b"IDAT", zlib.compress(raw, 9)) + _chunk(b"IEND", b""))


def read_png(data):
    """(width, height, rgb bytes) of a PNG this tool wrote (8-bit RGB, filter 0)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, w, h = 8, b"", 0, 0
    while pos < len(data):
        (n,) = struct.unpack(">I", data[pos:pos + 4])
        tag, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if tag == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            if depth != 8 or ctype != 2:
                raise ValueError("unsupported PNG")
        elif tag == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * 3
    rows = []
    for y in range(h):
        row = raw[y * (stride + 1):(y + 1) * (stride + 1)]
        if row[0] != 0:
            raise ValueError("unsupported PNG filter")
        rows.append(row[1:])
    return w, h, b"".join(rows)


def count_diff_pixels(a, b):
    """Number of pixels that differ between two RGB byte strings of equal size (-1: sizes differ)."""
    if len(a) != len(b):
        return -1
    if a == b:
        return 0
    n = 0
    for i in range(0, len(a), 3):
        if a[i:i + 3] != b[i:i + 3]:
            n += 1
    return n


def png_pixels(path):
    return read_png(Path(path).read_bytes())[2]


# ---------------------------------------------------------------- running the game

QEMU = ["qemu-arm", "-L", "/usr/arm-linux-gnueabihf"]  # KHR_EMULATOR: for a program that starts itself again


def is_arm(binary):
    """Whether an ELF file is for ARM (e_machine 40)."""
    try:
        with open(binary, "rb") as f:
            head = f.read(20)
    except OSError:
        return False
    return head[:4] == b"\x7fELF" and head[18:20] == b"\x28\x00"


def game_command(binary, env, rom):
    """Command line to run the game with the given environment, inside the build container."""
    envl = ["%s=%s" % kv for kv in env.items()]
    if is_arm(binary):  # under qemu-arm in the armhf image, which is not the build container
        return [str(REPO / "tools" / "arm.sh"), "sh", "env", *envl, "KHR_EMULATOR=" + " ".join(QEMU),
                *QEMU, str(binary), str(rom)]
    cmd = ["env", *envl, str(binary), str(rom)]
    if os.environ.get("CONTAINER_ID"):  # already inside the container
        return cmd
    return [str(REPO / "tools" / "container.sh"), "run", *cmd]


def summarize_checks(log):
    """KHR_RENDER3D=check lines of a log, summarised. The game numbers them by 3D frame (not by VBlank), so
    they cannot be tied to one shot: {frames, with_diff, worst_differ, worst_big} or {} if there are none."""
    rows = [(int(m.group(2)), int(m.group(4))) for m in CHECK_RE.finditer(log)]
    if not rows:
        return {}
    return {"frames": len(rows), "with_diff": sum(1 for d, _ in rows if d), "worst_differ": max(d for d, _ in rows),
            "worst_big": max(b for _, b in rows)}


def summarize_checks2d(log):
    """KHR_RENDER2D=check lines of a log: engine frames compared, those that differ, the most pixels and the
    largest channel difference in one."""
    frames = differ = worst = largest = 0
    for m in CHECK2D_RE.finditer(log):
        frames += 1
        n = int(m.group(3))
        if n:
            differ += 1
        worst = max(worst, n)
        largest = max(largest, int(m.group(5)))
    return {"frames": frames, "with_diff": differ, "worst_differ": worst, "largest": largest} if frames else None


def run_script(name, shots, binary, rom, workdir, savein, render3d, timeout, render2d=None, wide=False,
               extra=None):
    """Run one input script, dumping its checkpoint frames into workdir. Returns a result dict."""
    workdir.mkdir(parents=True, exist_ok=True)
    sav = workdir / "run.sav"
    if sav.exists():
        sav.unlink()
    if savein:
        khrun.prepare_save(INPUT_DIR / (name + ".txt"), savein, sav)
    frames = sorted({f for f, _ in shots})
    env = {
        "KHR_HEADLESS": "1",
        "KHR_SAVE": str(sav),
        "KHR_INPUT": "@" + str(INPUT_DIR / (name + ".txt")),
        "KHR_DUMP_DIR": str(workdir),
        "KHR_DUMP_FRAME": ",".join(str(f) for f in frames),
        "KHR_MODS": "0",  # never the player's own mods folder
    }
    env.update(khrun.script_env(INPUT_DIR / (name + ".txt")))
    env.update(extra or {})
    if render3d:
        env["KHR_RENDER3D"] = render3d
    if render2d:
        env["KHR_RENDER2D"] = render2d
    if wide:
        # the widened camera (the Vita's Widescreen display mode): drawn on the GPU, its one-screen view read
        # back; the game's view tests follow the projection, so these runs play differently from the chain
        env["KHR_RENDER2D"] = "gpu"
        env["KHR_WIDE"] = "2"
    t0 = time.time()
    try:
        proc = khrun.bounded(game_command(binary, env, rom), timeout)
    except subprocess.TimeoutExpired as e:
        if not is_arm(binary):
            raise
        # one slow or hung script under qemu does not cost the others' results
        proc = subprocess.CompletedProcess(e.cmd, 124, e.stdout or "", e.stderr or "")
    log = proc.stdout + proc.stderr
    (workdir / "log.txt").write_text(log)
    checks = summarize_checks(log)
    return {"name": name, "seconds": time.time() - t0, "returncode": proc.returncode, "save": sav,
            "checks": checks, "checks2d": summarize_checks2d(log), "dir": workdir}


def convert_dumps(workdir, frames, outdir, prefix, suffix="", out_suffix=None):
    """PPM dumps -> PNG in outdir. Returns {frame: png file name or None}. suffix "_one": the one-screen
    960x544 view the game writes beside each DS frame (layouts/)."""
    outdir.mkdir(parents=True, exist_ok=True)
    out = {}
    for f in frames:
        ppm = workdir / ("frame_%05d%s.ppm" % (f, suffix))
        if not ppm.exists():
            out[f] = None
            continue
        w, h, rgb = read_ppm(ppm.read_bytes())
        fn = "%s_%05d%s.png" % (prefix, f, suffix if out_suffix is None else out_suffix)
        (outdir / fn).write_bytes(write_png(w, h, rgb))
        out[f] = fn
    return out


# ---------------------------------------------------------------- two builds of the same script

SYNC_FIELDS = ("frame", "scene", "pending scene", "session state", "room", "event phase", "event cursor", "player x",
               "player y", "player z", "eye x", "eye y", "eye z", "target x", "target y", "target z", "random seed",
               "HP", "turns", "random state")


def first_parting(a, b):
    """Where two KHR_TRACE_SYNC files part: (frame, [names of the fields that differ]), or None. A file that ends
    earlier parts at its end."""
    with open(a) as fa, open(b) as fb:
        while True:
            la, lb = fa.readline(), fb.readline()
            if la == lb:
                if not la:
                    return None
                continue
            wa, wb = la.split(), lb.split()
            if not wa or not wb:
                return int((wa or wb)[0]), ["end of the run"]
            return int(wa[0]), [n for n, x, y in zip(SYNC_FIELDS, wa, wb) if x != y]


def largest_step(a, b):
    """The largest difference of a colour channel between two RGB byte strings of equal size (0-255)."""
    return max((abs(x - y) for x, y in zip(a, b) if x != y), default=0)


def compare_builds(name, main, other, rundir, shots):
    """What parts a script's run on another build from the main one's: the exit code, the save, the state trace and
    the pictures (already converted, "png" and "png_a" of its shots)."""
    out = {"seconds": round(other["seconds"]), "exit": other["returncode"], "shots": len(shots), "frames_differ": 0,
           "worst": 0, "worst_frame": None, "largest": 0, "missing": 0}
    saves = [r["save"].read_bytes() if r["save"].exists() else b"" for r in (main, other)]
    out["save_same"] = saves[0] == saves[1]
    out["save_bytes"] = sum(x != y for x, y in zip(*saves)) + abs(len(saves[0]) - len(saves[1]))
    out["parts"] = first_parting(main["dir"] / "sync.txt", other["dir"] / "sync.txt")
    for s in shots:
        if not s.get("png_a"):
            out["missing"] += 1
        elif s["vs_a"]:
            out["frames_differ"] += 1
            out["largest"] = max(out["largest"], largest_step(png_pixels(rundir / s["png"]),
                                                              png_pixels(rundir / s["png_a"])))
            if s["vs_a"] > out["worst"]:
                out["worst"], out["worst_frame"] = s["vs_a"], s["frame"]
    return out


def comparison_line(name, c):
    """One line of the --arm report."""
    line = "%s: exit %d, save %s, state %s, frames " % (
        name, c["exit"], "same" if c["save_same"] else "DIFFERS (%d bytes)" % c["save_bytes"],
        "same" if not c["parts"] else "PARTS at %d (%s)" % (c["parts"][0], ", ".join(c["parts"][1])))
    if c["frames_differ"]:
        line += "%d of %d differ, worst %d px at %s, largest step %d" % (
            c["frames_differ"], c["shots"], c["worst"], c["worst_frame"], c["largest"])
    else:
        line += "same (%d)" % (c["shots"] - c["missing"])
    return line + (", %d MISSING" % c["missing"] if c["missing"] else "") + ", %d s" % c["seconds"]


# ---------------------------------------------------------------- gallery

def previous_run(root, current):
    runs = sorted(p for p in root.iterdir()
                  if p.is_dir() and not p.is_symlink() and p.name != current.name
                  and (p / "manifest.json").exists()) if root.exists() else []
    return runs[-1] if runs else None


def mark_changes(shots, prev_dir, outdir):
    """Set shot['changed'] to None (no previous picture), 0 (same) or the number of pixels that differ."""
    prev = {}
    if prev_dir:
        try:
            for s in json.loads((prev_dir / "manifest.json").read_text())["shots"]:
                prev[(s["script"], s["frame"])] = (prev_dir, s)
        except (OSError, ValueError, KeyError):
            prev = {}
    for s in shots:
        s["changed"] = None
        old = prev.get((s["script"], s["frame"]))
        if not old or not s["png"] or not old[1].get("png"):
            continue
        try:
            s["changed"] = count_diff_pixels(png_pixels(outdir / s["png"]), png_pixels(old[0] / old[1]["png"]))
        except (OSError, ValueError):
            pass


def build_manifest(shots, meta):
    return {"meta": meta, "shots": shots}


def render_gallery(manifest):
    """The gallery page: one self-contained HTML file (images are the PNGs beside it)."""
    data = json.dumps(manifest).replace("</", "<\\/")
    return GALLERY_HTML.replace("__TITLE__", html.escape(manifest["meta"].get("title", "play tests"))) \
        .replace("__DATA__", data)


def embed_images(manifest, rundir):
    """A copy of the manifest whose image paths are base64 data URIs of the PNGs in rundir, for
    gallery.html: browsers that get only the opened file (Flatpak Firefox through the document
    portal) cannot load the PNGs beside index.html."""
    out = json.loads(json.dumps(manifest))
    for s in out["shots"]:
        for k in ("png", "png_a", "png_one", "png_wide"):
            if s.get(k):
                data = (Path(rundir) / s[k]).read_bytes()
                s[k] = "data:image/png;base64," + base64.b64encode(data).decode("ascii")
    return out


GALLERY_HTML = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>__TITLE__</title>
<style>
:root{color-scheme:dark}
body{margin:0;background:#15161a;color:#dde;font:14px system-ui,sans-serif}
header{position:sticky;top:0;z-index:5;background:#1e2027;padding:8px 14px;border-bottom:1px solid #333;display:flex;gap:14px;align-items:center;flex-wrap:wrap}
header h1{font-size:16px;margin:0}
header .sp{flex:1}
button{background:#2c3040;color:#dde;border:1px solid #444;border-radius:4px;padding:4px 10px;cursor:pointer;font:inherit}
button:hover{background:#3a4058}
h2{margin:18px 14px 6px;font-size:15px;color:#9bd}
.grid{display:flex;flex-wrap:wrap;gap:10px;padding:0 14px}
.card{width:176px;background:#1e2027;border:2px solid #333;border-radius:6px;padding:4px;cursor:pointer;position:relative}
.card img{width:100%;image-rendering:pixelated;display:block;background:#000;aspect-ratio:2/3}
.card .cap{font-size:11px;margin-top:3px;line-height:1.25}
.card .fr{color:#889}
.card.ok{border-color:#3a8a4a}.card.bad{border-color:#d44}.card.missing{opacity:.5}
.badge{position:absolute;top:6px;left:6px;font-size:10px;padding:1px 5px;border-radius:3px;color:#000;font-weight:bold}
.b-chg{background:#fb3}.b-same{background:#6a6;color:#000}.b-new{background:#8bf}.b-miss{background:#f66}.b-a{background:#f8f;top:22px}
.mark{position:absolute;top:6px;right:6px;font-size:14px}
#lb{display:none;position:fixed;inset:0;background:#0b0c0fee;z-index:10;overflow:auto}
#lb .bar{position:sticky;top:0;background:#1e2027;padding:8px 14px;display:flex;gap:10px;align-items:center;flex-wrap:wrap;z-index:2;border-bottom:1px solid #333}
#lb .stage{padding:14px;text-align:center}
#lb img{image-rendering:pixelated;background:#000;border:1px solid #444}
#lb input[type=text]{background:#111;color:#dde;border:1px solid #444;border-radius:4px;padding:4px 8px;width:340px;font:inherit}
.ok-btn.on{background:#2c7a3c}.bad-btn.on{background:#a33}
#exp{display:none;position:fixed;inset:6% 8%;z-index:20;background:#1e2027;border:1px solid #555;padding:12px;border-radius:6px}
#exp textarea{width:100%;height:80%;background:#111;color:#dde;font:12px monospace}
.small{font-size:12px;color:#99a}
</style></head><body>
<header><h1>__TITLE__</h1><span class="small" id="meta"></span><span class="sp"></span>
<label class="small"><input type="checkbox" id="onlychg"> only changed</label>
<label class="small"><input type="checkbox" id="onlybad"> only unreviewed/problems</label>
<span class="small" id="tally"></span>
<button id="exportbtn">Export problems</button></header>
<main id="main"></main>
<div id="lb"><div class="bar">
<button id="prev">&larr; prev</button><button id="next">next &rarr;</button>
<b id="lbcap"></b><span class="small" id="lbinfo"></span><span style="flex:1"></span>
<button class="ok-btn" id="okbtn">OK (o)</button><button class="bad-btn" id="badbtn">Problem (p)</button>
<input type="text" id="note" placeholder="note on the problem (optional)">
<button id="zoom">zoom 3x (z)</button><button id="abtn">show build A (a)</button><button id="close">close (Esc)</button>
<button id="vbtn">view: both (v)</button>
</div><div class="stage"><img id="big"> <img id="one"></div></div>
<div id="exp"><div class="small">Copy this text and paste it to Claude. <button id="expclose">close</button> <button id="expcopy">copy</button></div><textarea id="exptext" readonly></textarea></div>
<script>
const M=__DATA__;
const shots=M.shots;
const KEY=s=>s.script+":"+s.frame;
let V=JSON.parse(localStorage.getItem("khr_playtest_verdicts")||"{}");
const save=()=>localStorage.setItem("khr_playtest_verdicts",JSON.stringify(V));
let zoom=3,cur=-1,showA=false,visible=[];
const $=id=>document.getElementById(id);
$("meta").textContent=M.meta.run+" | "+shots.length+" shots"+(M.meta.previous?" | compared with "+M.meta.previous:"")
 +Object.entries(M.meta.render3d_check||{}).map(([n,c])=>" | 3D check "+n+": "+c.with_diff+"/"+c.frames+" frames differ, worst "+c.worst_differ+" px ("+c.worst_big+" by >4)").join("")
 +Object.entries(M.meta.render2d_check||{}).map(([n,c])=>" | 2D check "+n+": "+c.with_diff+"/"+c.frames+" engine frames differ").join("");
const VIEWS=["DS + 4:3 one screen","DS","4:3 one screen","widescreen (own run)"];let view=0;
function badge(s){
 let h="";
 if(!s.png)h+='<span class="badge b-miss">no image</span>';
 else if(s.changed===null||s.changed===undefined){if(M.meta.previous)h+='<span class="badge b-new">new</span>';}
 else if(s.changed===0)h+='<span class="badge b-same">same</span>';
 else h+='<span class="badge b-chg">changed '+(s.changed<0?'size':s.changed+' px')+'</span>';
 if(s.vs_a!==undefined&&s.vs_a!==null&&s.vs_a!==0)h+='<span class="badge b-a">A differs '+(s.vs_a<0?'size':s.vs_a+' px')+'</span>';
 return h;
}
function render(){
 const oc=$("onlychg").checked,ob=$("onlybad").checked;
 let html="",last=null;visible=[];
 shots.forEach((s,i)=>{
  const v=V[KEY(s)];
  if(oc&&!(s.changed>0||s.changed<0))return;
  if(ob&&v&&v.v==="ok")return;
  visible.push(i);
  if(s.script!==last){if(last!==null)html+="</div>";html+='<h2>'+s.script+'</h2><div class="grid">';last=s.script;}
  const cls=(v?(v.v==="ok"?" ok":" bad"):"")+(s.png?"":" missing");
  html+='<div class="card'+cls+'" data-i="'+i+'">'+(s.png?'<img loading="lazy" src="'+s.png+'">':'<img alt="">')+badge(s)
   +'<span class="mark">'+(v?(v.v==="ok"?"\u2705":"\u274c"):"")+'</span>'
   +'<div class="cap">'+esc(s.label)+'<div class="fr">'+s.script+' @ '+s.frame+'</div></div></div>';
 });
 if(last!==null)html+="</div>";
 $("main").innerHTML=html;
 let ok=0,bad=0;shots.forEach(s=>{const v=V[KEY(s)];if(v)v.v==="ok"?ok++:bad++;});
 $("tally").textContent=ok+" ok, "+bad+" problem, "+(shots.length-ok-bad)+" unreviewed";
}
function esc(t){return String(t).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));}
function open_(i){cur=i;showA=false;$("lb").style.display="block";show();}
function show(){
 const s=shots[cur],v=V[KEY(s)];
 const src=showA&&s.png_a?s.png_a:s.png;
 const im=$("big");im.src=src||"";im.style.width=(256*zoom)+"px";
 const wv=view===3&&s.png_wide;
 const one=$("one");one.src=(wv?s.png_wide:s.png_one)||"";one.style.width=(320*zoom)+"px";
 im.style.display=view<2?"":"none";one.style.display=view!==1&&(wv||s.png_one)?"":"none";
 $("vbtn").textContent="view: "+VIEWS[view]+" (v)";
 $("lbcap").textContent=s.label;
 let info=s.script+" @ frame "+s.frame+" ("+(visible.indexOf(cur)+1)+"/"+visible.length+")";
 if(showA)info+=" | BUILD A";
 $("lbinfo").textContent=info;
 $("okbtn").classList.toggle("on",!!v&&v.v==="ok");$("badbtn").classList.toggle("on",!!v&&v.v==="bad");
 $("note").value=v&&v.note||"";
 $("abtn").style.display=s.png_a?"":"none";$("zoom").textContent="zoom "+zoom+"x (z)";
}
function step(d){const k=visible.indexOf(cur);if(k<0)return;const n=visible[(k+d+visible.length)%visible.length];cur=n;showA=false;show();}
function mark(v){const k=KEY(shots[cur]);if(V[k]&&V[k].v===v)delete V[k];else V[k]={v:v,note:$("note").value};save();show();render();}
$("main").onclick=e=>{const c=e.target.closest(".card");if(c)open_(+c.dataset.i);};
$("next").onclick=()=>step(1);$("prev").onclick=()=>step(-1);
$("okbtn").onclick=()=>mark("ok");$("badbtn").onclick=()=>mark("bad");
$("note").oninput=()=>{const k=KEY(shots[cur]);if(V[k]&&V[k].v==="bad"){V[k].note=$("note").value;save();}};
$("zoom").onclick=()=>{zoom=zoom%4+1;if(zoom<2)zoom=2;show();};
$("abtn").onclick=()=>{showA=!showA;show();};
$("vbtn").onclick=()=>{view=(view+1)%(M.meta.wide?4:3);show();};
$("close").onclick=()=>{$("lb").style.display="none";cur=-1;};
$("onlychg").onchange=$("onlybad").onchange=render;
$("exportbtn").onclick=()=>{
 let t="Play-test problems, run "+M.meta.run+":\n";let n=0;
 shots.forEach(s=>{const v=V[KEY(s)];if(v&&v.v==="bad"){n++;t+="- "+s.script+" frame "+s.frame+" ("+s.label+")"+(v.note?": "+v.note:"")+"\n";}});
 if(!n)t+="(none marked)\n";
 $("exptext").value=t;$("exp").style.display="block";};
$("expclose").onclick=()=>$("exp").style.display="none";
$("expcopy").onclick=()=>{$("exptext").select();document.execCommand("copy");};
document.addEventListener("keydown",e=>{
 if(e.target.tagName==="INPUT"&&e.target.type==="text"){if(e.key==="Escape")e.target.blur();return;}
 if($("lb").style.display!=="block")return;
 if(e.key==="ArrowRight"||e.key===" "){e.preventDefault();step(1);}
 else if(e.key==="ArrowLeft"){e.preventDefault();step(-1);}
 else if(e.key==="Escape")$("close").onclick();
 else if(e.key==="o")mark("ok");else if(e.key==="p")mark("bad");
 else if(e.key==="v")$("vbtn").onclick();
 else if(e.key==="z")$("zoom").onclick();else if(e.key==="a"&&shots[cur].png_a)$("abtn").onclick();
});
render();
</script></body></html>
"""


# ---------------------------------------------------------------- main

def make_run_dir(root, now):
    base = now.strftime("%Y-%m-%d_%H%M")
    d, n = root / base, 2
    while d.exists():
        d = root / ("%s_%d" % (base, n))
        n += 1
    d.mkdir(parents=True)
    return d


def link_latest(root, rundir):
    link = root / "latest"
    try:
        if link.is_symlink() or link.is_file():
            link.unlink()
        elif link.exists():
            shutil.rmtree(link)
        link.symlink_to(rundir.name, target_is_directory=True)
    except OSError:
        shutil.copytree(rundir, link, dirs_exist_ok=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", default=os.environ.get("KHR_ROM") or str(DEFAULT_ROM))
    ap.add_argument("--scripts", nargs="+", choices=list(CHAIN), help="scripts to run (default: all; "
                    "scripts whose save comes from another script pull that one in)")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--with-a", metavar="BUILD_DIR_OR_BINARY", nargs="?", const="build/linux-a",
                    help="also run this comparison build (default build/linux-a) and flag shots that differ")
    ap.add_argument("--arm", metavar="BINARY", nargs="?", const="build/arm/khrevita",
                    help="also run the armhf build (tools/arm.sh build) under qemu-arm, each script from the main run's "
                    "save, and report which saves, states and shots differ; both sides draw the 3D in software unless "
                    "--render3d says otherwise (docs/port/arm.md)")
    ap.add_argument("--render3d", choices=["soft", "check"], help="KHR_RENDER3D mode ('check' reports the "
                    "GL/software 3D differences per shot)")
    ap.add_argument("--render2d", choices=["soft", "gpu", "check"], help="KHR_RENDER2D mode: the 2D composed in "
                    "software (the headless default), on the GPU, or both with the differences reported")
    ap.add_argument("--diff", action="store_true", help="mark shots whose image changed since the previous run")
    ap.add_argument("--diff-against", help="a playtest run folder to compare with instead of the previous one")
    ap.add_argument("--jobs", type=int, default=4, help="scripts to run at once")
    ap.add_argument("--timeout", type=int, default=1800, help="seconds per script run")
    ap.add_argument("--out", default=str(OUT_ROOT))
    ap.add_argument("--keep-saves", metavar="DIR", help="copy each script's final save to DIR/<script>.sav (game data: "
                    "under build/)")
    ap.add_argument("--coverage", metavar="FILE", help="mark the functions the runs of --binary enter in FILE "
                    "(KHR_COVERAGE; docs/port/coverage.md)")
    ap.add_argument("--mods", metavar="FOLDER",
                    help="play with the mods in FOLDER (docs/mods.md); each script's log is kept beside its pictures")
    ap.add_argument("--mods-shake", metavar="SEED[,FRAMES]",
                    help="with --mods: switch them on and off at random while the scripts play (KHR_MODS_SHAKE)")
    ap.add_argument("--wide", action="store_true", help="also run every script with the widened camera (the Vita's "
                    "Widescreen mode) for _wide.png views: not frame-deterministic against the 4:3 chain (each "
                    "starts from the chain's save, but the widened view tests change how the game plays)")
    args = ap.parse_args(argv)

    root = Path(args.out).resolve()
    names = resolve_scripts(args.scripts or list(CHAIN))
    texts = {n: (INPUT_DIR / (n + ".txt")).read_text() for n in names}
    shotlist = {n: parse_shots(texts[n]) for n in names}
    for n in names:
        if len(shotlist[n]) > MAX_DUMPS:
            sys.exit("%s has more than %d shots" % (n, MAX_DUMPS))
        if not shotlist[n] and n in (args.scripts or names):
            print("warning: %s has no '# shot' lines" % n, file=sys.stderr)

    if args.arm:
        if args.with_a:
            sys.exit("--arm and --with-a both fill the gallery's build A: use one")
        args.render3d = args.render3d or "soft"
    binary = REPO / args.binary
    rom = Path(args.rom).resolve()
    if not rom.exists():
        sys.exit("ROM not found: %s (use --rom)" % rom)
    abin = None
    if args.with_a or args.arm:
        abin = Path(args.with_a or args.arm)
        if abin.is_dir():
            abin = abin / "khrevita"
        abin = abin if abin.is_absolute() else REPO / abin

    root.mkdir(parents=True, exist_ok=True)
    now = datetime.datetime.now()
    rundir = make_run_dir(root, now)
    work = rundir / "work"
    t0 = time.time()
    results, awork, wwork = {}, {}, {}

    mods = {"KHR_MODS": str(Path(args.mods).resolve())} if args.mods else {}
    if args.mods and args.mods_shake:
        mods["KHR_MODS_SHAKE"] = args.mods_shake

    def job(n, which, b):
        src = CHAIN[n]
        wd = work / (n if which == "main" else n + "_" + which)
        # the wide runs start from the 4:3 chain's saves
        savein = (awork if which == "a" and not args.arm else results)[src]["save"] if src else None
        more = {**mods, "KHR_TRACE_SYNC": str(wd / "sync.txt")} if args.arm else mods
        if which == "wide":
            return run_script(n, shotlist[n], b, rom, wd, savein, None, args.timeout, wide=True, extra=mods)
        r = run_script(n, shotlist[n], b, rom, wd, savein, args.render3d, args.timeout, args.render2d,
                       extra={"KHR_COVERAGE": str(Path(args.coverage).resolve()), **more}
                       if args.coverage and which == "main" else more)
        if args.arm and which == "a":
            for ppm in wd.glob("*_one.ppm"):
                ppm.unlink()  # the same picture in the one-screen layout: 1.5 MB each that nothing shows
        return r

    for runs, which, b in ((results, "main", binary), (awork, "a", abin), (wwork, "wide", binary)):
        if which == "a" and not abin:
            continue
        if which == "wide" and not args.wide:
            continue
        pending = list(names)
        while pending:
            ready = [n for n in pending if not CHAIN[n] or CHAIN[n] in (results if which == "wide" or args.arm else runs)]
            with ThreadPoolExecutor(args.jobs) as ex:
                futs = {n: ex.submit(job, n, which, b) for n in ready}
                for n, fu in futs.items():
                    runs[n] = fu.result()
                    r = runs[n]
                    print("%s%s: %.0fs, exit %d" % (n, {"main": "", "a": " (armhf)" if args.arm else " (build A)", "wide": " (wide)"}[which], r["seconds"],
                                                    r["returncode"]), flush=True)
            pending = [n for n in pending if n not in runs]

    if args.keep_saves:
        keep = Path(args.keep_saves)
        keep.mkdir(parents=True, exist_ok=True)
        for n in names:
            shutil.copyfile(results[n]["save"], keep / (n + ".sav"))

    shots = []
    for n in names:
        frames = sorted({f for f, _ in shotlist[n]})
        pngs = convert_dumps(results[n]["dir"], frames, rundir, n)
        ones = convert_dumps(results[n]["dir"], frames, rundir, n, "_one")
        apngs = convert_dumps(awork[n]["dir"], frames, rundir, n + "_a") if abin else {}
        wides = convert_dumps(wwork[n]["dir"], frames, rundir, n, "_one", "_wide") if args.wide else {}
        for f, label in shotlist[n]:
            s = {"script": n, "frame": f, "label": label, "png": pngs.get(f), "png_one": ones.get(f)}
            if args.wide:
                s["png_wide"] = wides.get(f)
            if abin:
                s["png_a"] = apngs.get(f)
                s["vs_a"] = None
                if s["png"] and s["png_a"]:
                    s["vs_a"] = count_diff_pixels(png_pixels(rundir / s["png"]), png_pixels(rundir / s["png_a"]))
            if not s["png"]:
                print("warning: no frame dumped for %s @ %d (%s)" % (n, f, label), file=sys.stderr)
            shots.append(s)

    versus = {}
    if args.arm:
        for n in names:
            versus[n] = compare_builds(n, results[n], awork[n], rundir, [s for s in shots if s["script"] == n])
            if not versus[n]["save_same"] or versus[n]["parts"] or versus[n]["exit"] or versus[n]["missing"]:
                shutil.copyfile(awork[n]["dir"] / "log.txt", rundir / (n + "_arm.log"))

    prev = None
    if args.diff or args.diff_against:
        prev = Path(args.diff_against) if args.diff_against else previous_run(root, rundir)
        mark_changes(shots, prev, rundir)

    meta = {"title": "khReVita play tests", "run": rundir.name, "previous": prev.name if prev else None,
            "binary": str(args.binary), "render3d": args.render3d, "wide": bool(args.wide),
            "seconds": round(time.time() - t0, 1), "scripts": names, "arm": versus,
            "render3d_check": {n: results[n]["checks"] for n in names if results[n]["checks"]},
            "render2d": args.render2d,
            "render2d_check": {n: results[n]["checks2d"] for n in names if results[n]["checks2d"]}}
    manifest = build_manifest(shots, meta)
    (rundir / "manifest.json").write_text(json.dumps(manifest, indent=1))
    (rundir / "index.html").write_text(render_gallery(manifest))
    (rundir / "gallery.html").write_text(render_gallery(embed_images(manifest, rundir)))
    if args.mods:
        for n in names:
            shutil.copyfile(results[n]["dir"] / "log.txt", rundir / (n + ".log"))
    shutil.rmtree(work)  # raw dumps and save files are bulky game data
    link_latest(root, rundir)

    for n, c in meta["render3d_check"].items():
        print("3D check %s: %d frames, %d differ (worst %d px, %d by more than 4 steps)" % (
            n, c["frames"], c["with_diff"], c["worst_differ"], c["worst_big"]))
    for n, c in meta["render2d_check"].items():
        print("2D check %s: %d engine frames, %d differ (worst %d px, largest difference %d of 255)" % (
            n, c["frames"], c["with_diff"], c["worst_differ"], c["largest"]))
    for n, c in versus.items():
        print("armhf " + comparison_line(n, c))
    if versus:
        print("armhf: %d of %d scripts with the same save, %d with the same state on every frame, %d of %d shots the same" % (
            sum(c["save_same"] for c in versus.values()), len(versus), sum(not c["parts"] for c in versus.values()),
            sum(1 for s in shots if s["png_a"] and s["vs_a"] == 0), len(shots)))
    ok = sum(1 for s in shots if s["png"])
    chg = sum(1 for s in shots if s.get("changed"))
    print("%d shots (%d with images), %.0fs%s" % (len(shots), ok, time.time() - t0,
                                                 (", %d changed" % chg) if prev else ""))
    print("gallery: %s" % (rundir / "index.html"))
    print("latest:  %s (self-contained: %s)" % (root / "latest" / "index.html",
                                                 root / "latest" / "gallery.html"))
    return 0 if ok == len(shots) else 1


if __name__ == "__main__":
    sys.exit(main())
