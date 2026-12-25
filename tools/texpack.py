#!/usr/bin/env python3
"""A made-up texture pack to measure with (docs/port/vita.md, "Heavy texture packs: to measure").

    python3 tools/texpack.py SEEN OUT [--times 8] [--kind noise|flat|scaled]

SEEN is a folder that KHR_TEX_DUMP=SEEN filled while the game was played: only the names (the textures' numbers), the sizes and
which texels are see-through are taken from it. OUT becomes a mod folder with a PNG for each, `--times` its size (at most 1024 a side):
  noise   soft clouds in a colour that goes by the number (the default: files as large as painted ones)
  flat    a plain colour with a frame (small files)
  scaled  the game's own picture made larger, with fine detail added: looks right, but it is game data and must stay under build/
Needs Pillow and numpy."""
import argparse
import zlib
from pathlib import Path

import numpy as np
from PIL import Image


def clouds(rng, w, h):
    """Smooth noise that repeats at the edges, -1 to 1."""
    out = np.zeros((h, w))
    cells, weight = 4, 1.0
    while cells <= min(w, h) // 2:
        grid = rng.random((cells, cells)).astype(np.float32) * 2 - 1
        big = Image.fromarray(np.tile(grid, (3, 3))).resize((w * 3, h * 3), Image.BICUBIC)
        out += weight * np.asarray(big)[h:2 * h, w:2 * w]
        cells, weight = cells * 2, weight * 0.55
    return out / max(1e-6, np.abs(out).max())


def picture(kind, seen, name, times):
    w, h = seen.width * times, seen.height * times
    rng = np.random.default_rng(zlib.crc32(name.encode()))
    alpha = np.asarray(seen.getchannel("A"))
    if kind == "scaled":
        rgb = np.asarray(seen.convert("RGB").resize((w, h), Image.LANCZOS)).astype(float)
        rgb += clouds(rng, w, h)[..., None] * 10
    else:
        rgb = np.ones((h, w, 3)) * rng.integers(60, 200, 3)
        if kind == "noise":
            rgb += clouds(rng, w, h)[..., None] * 50 + clouds(rng, w, h)[..., None] * rng.integers(-30, 30, 3)
        rgb[:times] = rgb[:, :times] = 230  # its edge can be seen: whether it repeats, mirrors or stops
    out = np.zeros((h, w, 4), np.uint8)
    out[..., :3] = np.clip(rgb, 0, 255)
    out[..., 3] = np.asarray(Image.fromarray(alpha).resize((w, h), Image.BILINEAR if kind == "scaled" else Image.NEAREST))
    return Image.fromarray(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("seen", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--times", type=int, default=8, choices=(1, 2, 4, 8))
    ap.add_argument("--kind", default="noise", choices=("noise", "flat", "scaled"))
    a = ap.parse_args()
    (a.out / "textures").mkdir(parents=True, exist_ok=True)
    (a.out / "mod.ini").write_text("name = Test pack (%s, %d times)\nauthor = tools/texpack.py\n"
                                   "description = Made-up textures to measure with.\n" % (a.kind, a.times))
    count = size = texels = 0
    for f in sorted(a.seen.glob("*.png")):
        seen = Image.open(f).convert("RGBA")
        times = a.times
        while max(seen.size) * times > 1024:
            times //= 2
        to = a.out / "textures" / f.name
        picture(a.kind, seen, f.stem, times).save(to)
        count, size = count + 1, size + to.stat().st_size
        texels += seen.width * seen.height * times * times
    print("%d textures, %.1f MiB of files, %.1f MiB as 32-bit texels" % (count, size / 2**20, texels * 4 / 2**20))


if __name__ == "__main__":
    main()
