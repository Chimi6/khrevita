#!/usr/bin/env python3
"""The screens of an input script taken apart: each engine's layers by themselves (docs/port/one_screen_menus.md).

    python3 tools/layers.py <script> <frame>[,<frame>...] [--save build/saves/<x>.sav] [--out build/layers]

Plays tools/input/<script>.txt from the save it starts from, dumps the frames' registers and memory, and has
`build/linux/draw_replay layers` draw every layer alone. For each frame a folder <out>/<script>_<frame>/ with
`upper_bg1.png` ... `lower_obj.png` (see-through where the layer has no dot), `upper_no_bg1.png` ... (the screen without
that layer), `screens.png` (both screens as the DS shows
them), `one.png` (the one-screen view), `layers.txt` (registers and sprites) and `sheet.png`, all of it side by side.
Pictures of the game: they stay under build/. Needs Pillow."""
import argparse
import os
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402
import playtest  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
NAMES = ["bg0", "bg1", "bg2", "bg3", "obj"]


def read_pam(path):
    data = path.read_bytes()
    head, body = data.split(b"ENDHDR\n", 1)
    field = dict(l.split(b" ", 1) for l in head.split(b"\n")[1:] if b" " in l)
    return Image.frombytes("RGBA", (int(field[b"WIDTH"]), int(field[b"HEIGHT"])), body)


def sheet(folder):
    """The screens and their layers on a chequered ground, to look at."""
    cells = []
    screens = Image.open(folder / "screens.png")
    for k, s in enumerate(("upper", "lower")):
        cells.append((s, screens.crop((0, 192 * k, 256, 192 * k + 192)).convert("RGBA")))
        for n in NAMES:
            p = folder / ("%s_%s.png" % (s, n))
            cells.append((s + " " + n, Image.open(p) if p.exists() else None))
    out = Image.new("RGB", (6 * 260, 2 * 208), (70, 70, 70))
    ground = Image.new("RGBA", (256, 192), (255, 0, 255, 255))
    draw = ImageDraw.Draw(ground)
    for y in range(0, 192, 8):
        for x in range(y % 16, 256, 16):
            draw.rectangle((x, y, x + 7, y + 7), fill=(200, 0, 200, 255))
    draw = ImageDraw.Draw(out)
    for i, (label, im) in enumerate(cells):
        x, y = i % 6 * 260 + 2, i // 6 * 208
        draw.text((x, y), label, fill="white")
        if im:
            out.paste(Image.alpha_composite(ground, im).convert("RGB"), (x, y + 13))
    out.save(folder / "sheet.png")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script")
    ap.add_argument("frames")
    ap.add_argument("--save", help="the save to start from (default: build/saves/<the script it follows>.sav)")
    ap.add_argument("--out", default="build/layers")
    ap.add_argument("--rom", default=os.environ.get("KHR_ROM") or str(playtest.DEFAULT_ROM))
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--env", nargs="*", default=[], help="more switches, KHR_X=value")
    ap.add_argument("--input", help="another script file (the save and switches stay <script>'s)")
    a = ap.parse_args()
    frames = sorted(int(f) for f in a.frames.split(","))
    path = REPO / "tools" / "input" / (a.script + ".txt")
    out = REPO / a.out
    raw = out / ("raw_" + a.script)
    raw.mkdir(parents=True, exist_ok=True)
    sav = raw / "run.sav"
    before = playtest.CHAIN.get(a.script)
    source = Path(a.save) if a.save else REPO / "build" / "saves" / (before + ".sav") if before else None
    if source:
        khrun.prepare_save(path, source, sav)
    elif sav.exists():
        sav.unlink()
    env = {"KHR_HEADLESS": "1", "KHR_SAVE": str(sav), "KHR_INPUT": "@" + str(a.input or path), "KHR_DUMP_DIR": str(raw),
           "KHR_DUMP_FRAME": ",".join(map(str, frames)), "KHR_DUMP_STATE": "1", "KHR_DUMP_GX": "8", "KHR_DUMP_POLYS": "1"}
    env.update(khrun.script_env(path))
    env.update(e.split("=", 1) for e in a.env)
    with open(raw / "log.txt", "w") as log:
        subprocess.run(playtest.game_command(a.binary, env, a.rom), cwd=REPO, stdout=log, stderr=log, timeout=1200)
    lines = []
    for f in frames:
        folder = out / ("%s_%05d" % (a.script, f))
        folder.mkdir(exist_ok=True)
        if not (raw / ("state_%05d.bin" % f)).exists():
            sys.exit("frame %d was not reached (see %s)" % (f, raw / "log.txt"))
        lines.append("%s %s %s\n" % (raw / ("state_%05d.bin" % f), raw / ("gx_%05d.bin" % f), folder))
    cmd = ["build/linux/draw_replay", "layers"]
    if not os.environ.get("CONTAINER_ID"):
        cmd = [str(REPO / "tools" / "container.sh"), "run"] + cmd
    subprocess.run(cmd, cwd=REPO, input="".join(lines), text=True, check=True)
    for f in frames:
        folder = out / ("%s_%05d" % (a.script, f))
        for p in folder.glob("*.pam"):
            read_pam(p).save(p.with_suffix(".png"))
            p.unlink()
        Image.open(raw / ("frame_%05d.ppm" % f)).save(folder / "screens.png")
        Image.open(raw / ("frame_%05d_one.ppm" % f)).save(folder / "one.png")
        polys = raw / ("polys_%05d.txt" % f)
        if polys.exists():
            polys.replace(folder / "polys.txt")
        for kind in ("state_%05d.bin", "gx_%05d.bin", "frame_%05d.ppm", "frame_%05d_one.ppm"):
            p = raw / (kind % f)
            if p.exists():
                p.unlink()
        sheet(folder)
        print(folder)


if __name__ == "__main__":
    main()
