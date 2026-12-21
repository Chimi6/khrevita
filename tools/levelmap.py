#!/usr/bin/env python3
"""Draw a room's floor levels from above, from KHR_PROBE_FLOOR lines (docs/port/input_scripts.md).

    python3 tools/levelmap.py <log> <out.png> [--scale N] [--mark x,z ...]

With several KHR_PROBE_Y starts in one run (each line ends with its start height), a cell's levels are the
surfaces found below each start (a start inside a solid finds the next one down). The cell is coloured by
its highest level (dark low, bright high, a hue step every 2 units) and labelled with it; lower levels under
an overhang are listed small beneath. With KHR_DUMP_MESH's MFC lines in the same log the mesh's walls are drawn
on top (white: more than 2.2 units tall, orange: lower), labelled with their top height. +x right, +z down, grid lines every 5 units."""
import colorsys
import sys
from collections import defaultdict
from PIL import Image, ImageDraw


def main(argv):
    args = argv[1:]
    marks, scale = [], 28
    while "--mark" in args:
        i = args.index("--mark")
        marks.append(tuple(map(float, args[i + 1].split(","))))
        del args[i:i + 2]
    if "--scale" in args:
        i = args.index("--scale")
        scale = int(args[i + 1])
        del args[i:i + 2]
    log, out = args
    cells = defaultdict(set)
    for line in open(log, errors="replace"):
        if not line.startswith("FLR "):
            continue
        p = line.split()
        x, z, y = float(p[1]), float(p[2]), float(p[3])
        start = float(p[5]) if len(p) > 5 else 99
        if y >= 0 and y < start - 0.05:
            cells[(x, z)].add(round(y * 2) / 2)
        else:
            cells[(x, z)]
    xs = sorted({k[0] for k in cells})
    zs = sorted({k[1] for k in cells})
    step = min(b - a for a, b in zip(xs, xs[1:])) if len(xs) > 1 else 1
    x0, z0 = xs[0] - step / 2, zs[0] - step / 2
    W, H = int((xs[-1] - xs[0] + step) * scale), int((zs[-1] - zs[0] + step) * scale)
    img = Image.new("RGB", (W, H), (0, 0, 30))
    d = ImageDraw.Draw(img)
    P = lambda x, z: ((x - x0) * scale, (z - z0) * scale)
    for (x, z), levels in cells.items():
        if not levels:
            continue
        top = max(levels)
        r, g, b = colorsys.hsv_to_rgb((top / 2 % 6) / 6, 0.55, min(1, 0.35 + top / 25))
        a, c = P(x - step / 2, z - step / 2), P(x + step / 2, z + step / 2)
        d.rectangle([a, c], fill=(int(r * 255), int(g * 255), int(b * 255)), outline=(0, 0, 0))
        d.text((a[0] + 2, a[1] + 1), "%g" % top, fill=(255, 255, 255))
        low = sorted(levels)[:-1]
        if low and scale >= 24:
            d.text((a[0] + 2, a[1] + scale * step / 2), ",".join("%g" % v for v in low[-2:]), fill=(200, 200, 0))
    for gx in range(int(xs[0]) // 5 * 5, int(xs[-1]) + 1, 5):
        d.line([P(gx, z0), P(gx, zs[-1] + step)], fill=(0, 200, 200))
        d.text((P(gx, z0)[0] + 2, 0), str(gx), fill=(0, 255, 255))
    for gz in range(int(zs[0]) // 5 * 5, int(zs[-1]) + 1, 5):
        d.line([P(x0, gz), P(xs[-1] + step, gz)], fill=(0, 200, 200))
        d.text((0, P(x0, gz)[1] + 2), str(gz), fill=(0, 255, 255))
    # walls of the collision mesh (KHR_DUMP_MESH's MFC lines in the same log): steep faces as lines, labelled
    # with their top height at their middle
    for line in open(log, errors="replace"):
        if not line.startswith("MFC "):
            continue
        q = line.split()
        if abs(float(q[8])) > 0.5:
            continue
        v = list(map(float, q[11:]))
        pts = [(v[i], v[i + 1], v[i + 2]) for i in range(0, len(v), 3)]
        top = max(p[1] for p in pts)
        low = min(p[1] for p in pts)
        flat = [P(p[0], p[2]) for p in pts]
        d.line(flat + [flat[0]], fill=(255, 255, 255) if top - low > 2.2 else (255, 140, 0), width=2)
        mx = sum(f[0] for f in flat) / len(flat)
        mz = sum(f[1] for f in flat) / len(flat)
        if scale >= 24 and max(abs(flat[0][0] - f[0]) + abs(flat[0][1] - f[1]) for f in flat) > scale * 0.8:
            d.text((mx, mz), "%g" % round(top, 1), fill=(255, 255, 255))
    for x, z in marks:
        cx, cz = P(x, z)
        d.ellipse([cx - 6, cz - 6, cx + 6, cz + 6], outline=(255, 0, 255), width=3)
    img.save(out)


if __name__ == "__main__":
    main(sys.argv)
