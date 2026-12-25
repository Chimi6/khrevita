#!/usr/bin/env python3
"""Mockups of one-screen menus, 960x544, put together from the game's real layers (docs/port/one_screen_menus.md).

    python3 tools/mockup.py            # every tools/mockups/*.txt over build/layers/ into build/mockups/

A mockup is a layout file as render/khr_layout.c reads them (docs/port/layouts.md), so what is agreed on can be used as it is;
two comment lines at its top say what it is made of and what it is:
    #! screen <group> | <title> | <words about it>
    #! from <folder of build/layers> [<folder> ...]      (made by tools/layers.py; the first is the main picture)
Writes <name>_<folder>.png and build/mockups/index.html, today's picture beside each. All of it is game art: it stays under build/."""
import html
import sys
from pathlib import Path

import numpy as np
from PIL import Image

REPO = Path(__file__).resolve().parent.parent
LAYERS = REPO / "build" / "layers"
OUT = REPO / "build" / "mockups"
W, H = 960, 544


def picture(folder, screen, only, without):
    """A DS screen as RGBA: whole, one layer of it, or without one."""
    if only or without:
        name = "%s_%s%s.png" % (screen, "no_" if without else "", only or without)
        p = folder / name
        if p.exists():
            return np.array(Image.open(p))
        return np.zeros((192, 256, 4), np.uint8) if only else picture(folder, screen, None, None)
    im = Image.open(folder / "screens.png").convert("RGBA")
    return np.array(im.crop((0, 0, 256, 192) if screen == "upper" else (0, 192, 256, 384)))


def blit(out, src, s, d, smooth=False):
    sx, sy, sw, sh = s
    dx, dy, dw, dh = d
    x0, x1 = max(0, round(dx)), min(W, round(dx + dw))
    y0, y1 = max(0, round(dy)), min(H, round(dy + dh))
    if x1 <= x0 or y1 <= y0:
        return
    u = sx + (np.arange(x0, x1) + .5 - dx) * sw / dw
    v = sy + (np.arange(y0, y1) + .5 - dy) * sh / dh
    if smooth:
        u, v = np.clip(u - .5, 0, 255), np.clip(v - .5, 0, 191)
        i, j = np.minimum(u.astype(int), 254), np.minimum(v.astype(int), 190)
        fu, fv = (u - i)[None, :, None], (v - j)[:, None, None]
        p = src.astype(float)
        c = ((p[j][:, i] * (1 - fu) + p[j][:, i + 1] * fu) * (1 - fv) + (p[j + 1][:, i] * (1 - fu) + p[j + 1][:, i + 1] * fu) * fv)
    else:
        c = src[np.clip(v.astype(int), 0, 191)][:, np.clip(u.astype(int), 0, 255)].astype(float)
    a = c[:, :, 3:] / 255
    out[y0:y1, x0:x1] = out[y0:y1, x0:x1] * (1 - a) + c[:, :, :3] * a


def slices(s, d, cut, scale):
    """The nine pieces of a shape whose middle is stretched and whose edges are not."""
    l, t, r, b = cut
    sx, sy, sw, sh = s
    dx, dy, dw, dh = d
    xs = [(sx, l, dx, l * scale), (sx + l, sw - l - r, dx + l * scale, dw - (l + r) * scale), (sx + sw - r, r, dx + dw - r * scale, r * scale)]
    ys = [(sy, t, dy, t * scale), (sy + t, sh - t - b, dy + t * scale, dh - (t + b) * scale), (sy + sh - b, b, dy + dh - b * scale, b * scale)]
    for y in ys:
        for x in xs:
            if x[1] > 0 and y[1] > 0 and x[3] > 0 and y[3] > 0:
                yield (x[0], y[0], x[1], y[1]), (x[2], y[2], x[3], y[3])


def render(lines, folder):
    out = np.zeros((H, W, 3), float)
    for line in lines:
        tok = line.split("#")[0].split()
        if not tok:
            continue
        if tok[0] == "fill":
            out[:] = [int(tok[1][i:i + 2], 16) for i in (0, 2, 4)]
            continue
        assert tok[0] == "shape", line
        screen, nums, i = tok[1], [], 2
        while tok[i] != "to":
            nums.append(float(tok[i]))
            i += 1
        s = nums or [0, 0, 256, 192]
        d = [float(v) for v in tok[i + 1:i + 5]]
        i += 5
        only = without = cut = None
        scale, smooth = 1, False
        while i < len(tok):
            if tok[i] == "only":
                only, i = tok[i + 1], i + 2
            elif tok[i] == "without":
                without, i = tok[i + 1], i + 2
            elif tok[i] == "slice":
                cut, scale, i = [float(v) for v in tok[i + 1:i + 5]], float(tok[i + 5]), i + 6
            elif tok[i] == "smooth":
                smooth, i = True, i + 1
            else:
                sys.exit("unknown option %s in: %s" % (tok[i], line))
        src = picture(folder, screen, only, without)
        for a, b in slices(s, d, cut, scale) if cut else [(s, d)]:
            blit(out, src, a, b, smooth)
    return Image.fromarray(np.clip(out + .5, 0, 255).astype(np.uint8))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    groups = {}
    for f in sorted((REPO / "tools" / "mockups").glob("*.txt")):
        text = f.read_text().splitlines()
        head = [l[2:].strip() for l in text if l.startswith("#!")]
        lines = [l for l in text if not l.startswith("#")]
        group, title, words = [p.strip() for p in head[0].split(" ", 1)[1].split("|")]
        for k, name in enumerate(head[1].split()[1:]):
            folder = LAYERS / name
            if not folder.exists():
                print("missing", folder)
                continue
            png = "%s_%s.png" % (f.stem, name)
            render(lines, folder).save(OUT / png)
            Image.open(folder / "one.png").save(OUT / ("today_%s.png" % name))
            groups.setdefault(group, {}).setdefault(name, []).append((title, words, png))
    page = ["<!doctype html><meta charset=utf-8><title>One-screen menus: mockups</title><meta name=viewport content='width=device-width'>",
            "<style>body{background:#14161c;color:#dfe3ea;font:16px/1.45 sans-serif;margin:24px}h1{font-size:26px}h2{margin:44px 0 4px;"
            "border-top:1px solid #39404d;padding-top:18px}.row{display:grid;grid-template-columns:1fr 1fr;gap:18px;margin:14px 0 26px}"
            "figure{margin:0}img{width:100%;display:block;border:1px solid #39404d}figcaption{padding:6px 2px;color:#aeb6c4}b{color:#fff}"
            "nav a{color:#8fb8ff;margin-right:16px}@media(max-width:900px){.row{grid-template-columns:1fr}}</style>",
            "<h1>One-screen menus: mockups</h1><p>Left: today's picture. Right: the proposals, made from the same moment of the game. "
            "Click a picture for its real size (960&times;544, the Vita's screen).</p><nav>"]
    page += ["<a href='#%s'>%s</a>" % (html.escape(g), html.escape(g)) for g in groups]
    page.append("</nav>")
    for g, shots in groups.items():
        page.append("<h2 id='%s'>%s</h2>" % (html.escape(g), html.escape(g)))
        for name, props in shots.items():
            page.append("<div class=row><figure><a href='today_%s.png'><img src='today_%s.png'></a><figcaption><b>Today</b></figcaption></figure>"
                        % (name, name))
            for i, (title, words, png) in enumerate(props):
                if i:
                    page.append("<figure></figure>" if i % 2 == 0 else "")
                page.append("<figure><a href='%s'><img src='%s'></a><figcaption><b>%s</b> %s</figcaption></figure>"
                            % (png, png, html.escape(title), html.escape(words)))
            page.append("</div>")
    proof = sorted((OUT / "proof").glob("*.png")) # the port's own pictures with one_menus=1, put there by hand
    if proof:
        page.append("<h2>Built: the save and load screens in the game (one_menus=1)</h2><div class=row>")
        page += ["<figure><a href='proof/%s'><img src='proof/%s'></a><figcaption>%s</figcaption></figure>"
                 % (f.name, f.name, html.escape(f.stem[3:].replace("_", " "))) for f in proof]
        page.append("</div>")
    (OUT / "index.html").write_text("\n".join(page))
    print(OUT / "index.html")


if __name__ == "__main__":
    main()
