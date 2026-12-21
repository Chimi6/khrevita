#!/usr/bin/env python3
"""A self-contained screenshot gallery of frames dumped on the Vita (or any folder of dumps).

The game writes `frame_NNNNN.ppm` (both DS screens) and `frame_NNNNN_one.ppm` (the one-screen 960x544
view, layouts/) under KHR_DUMP_DIR (on the Vita, e.g. ux0:data/khrevita/dumps, set in env.txt with
KHR_DUMP_FRAME). This fetches them over vitacompanion's FTP (or reads a local folder), converts them to PNG
and writes one HTML page with every picture embedded (base64), the play-test gallery's page
(tools/playtest.py): it opens in a browser that is handed only that file, such as Flatpak Firefox.

    python3 tools/vita_gallery.py                        # fetch ux0:data/khrevita/dumps
    python3 tools/vita_gallery.py --remote ux0:data/khrevita/dumps --label "title at 444 MHz"
    python3 tools/vita_gallery.py --local build/vita/dumps

Output: docs/generated/vita/<YYYY-MM-DD_HHMM>/gallery.html (gitignored: the pictures are game data and are
never committed or uploaded). Standard library only.
"""
import argparse
import datetime
import ftplib
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import playtest  # noqa: E402
import vita_deploy  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
OUT_ROOT = REPO / "docs" / "generated" / "vita"
FRAME_RE = re.compile(r"^frame_(\d+)(_one)?\.ppm$")
MENU_RE = re.compile(r"^menu_(\d+)\.ppm$")  # the settings menu's pages (KHR_MENU_DUMP): 960x544


def fetch(remote, into):
    """The dumps in the Vita folder `remote` into the local folder `into`."""
    f = vita_deploy.ftp()
    names = []
    f.retrlines("NLST " + remote, names.append)
    got = 0
    for n in names:
        n = n.split("/")[-1]
        if FRAME_RE.match(n) or MENU_RE.match(n):
            with open(into / n, "wb") as fh:
                f.retrbinary("RETR %s/%s" % (remote, n), fh.write)
            got += 1
    f.quit()
    return got


def build(src, outdir, label, menu_labels=None):
    """PNGs and the gallery page in outdir from the dumps in src. Returns the number of pictures."""
    frames = sorted({int(m.group(1)) for m in (FRAME_RE.match(p.name) for p in src.iterdir()) if m})
    outdir.mkdir(parents=True, exist_ok=True)
    shots = []
    for f in frames:
        s = {"script": "vita", "frame": f, "label": "%s frame %d" % (label, f) if label else "frame %d" % f}
        for suffix, key in (("", "png"), ("_one", "png_one")):
            ppm = src / ("frame_%05d%s.ppm" % (f, suffix))
            s[key] = None
            if ppm.exists():
                w, h, rgb = playtest.read_ppm(ppm.read_bytes())
                fn = "vita_%05d%s.png" % (f, suffix)
                (outdir / fn).write_bytes(playtest.write_png(w, h, rgb))
                s[key] = fn
        shots.append(s)
    menus = sorted(int(m.group(1)) for m in (MENU_RE.match(p.name) for p in src.iterdir()) if m)
    for n in menus:
        w, h, rgb = playtest.read_ppm((src / ("menu_%05d.ppm" % n)).read_bytes())
        fn = "menu_%05d.png" % n
        (outdir / fn).write_bytes(playtest.write_png(w, h, rgb))
        name = (menu_labels or {}).get(n, "poll %d" % n)
        shots.append({"script": "vita", "frame": n, "label": "settings menu: %s" % name, "png": fn, "png_one": fn})
    manifest = {"meta": {"title": "khReVita on the Vita", "run": outdir.name, "previous": None, "scripts": ["vita"]},
                "shots": shots}
    (outdir / "gallery.html").write_text(playtest.render_gallery(playtest.embed_images(manifest, outdir)))
    return len(frames) + len(menus)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--remote", default=vita_deploy.DATA + "/dumps", help="the Vita folder with the dumps")
    ap.add_argument("--local", help="a local folder with the dumps instead of the Vita")
    ap.add_argument("--label", default="", help="a caption for the shots")
    ap.add_argument("--menu-labels", default="", help="names for menu dumps: 1512=Main,1524=Display")
    ap.add_argument("--out", default=str(OUT_ROOT))
    args = ap.parse_args(argv)
    labels = {int(k): v for k, v in (x.split("=", 1) for x in args.menu_labels.split(",") if "=" in x)}
    outdir = Path(args.out) / datetime.datetime.now().strftime("%Y-%m-%d_%H%M")
    if args.local:
        n = build(Path(args.local), outdir, args.label, labels)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            try:
                got = fetch(args.remote, Path(tmp))
            except (OSError, ftplib.Error) as e:
                sys.exit("cannot fetch from the Vita: %s" % e)
            print("fetched %d dumps from %s" % (got, args.remote))
            n = build(Path(tmp), outdir, args.label, labels)
    print("%d pictures: %s" % (n, outdir / "gallery.html"))
    return 0 if n else 1


if __name__ == "__main__":
    sys.exit(main())
