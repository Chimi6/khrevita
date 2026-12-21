#!/usr/bin/env python3
"""Draw a stage collision mesh from above, from the MFC lines of KHR_DUMP_MESH (docs/port/input_scripts.md).

    python3 tools/meshmap.py <log> <out.png> [x0 x1 z0 z1] [--scale N] [--mark x,z ...] [--act FRAME]

Floors (faces whose normal points up) are filled with a grey that brightens with height, their height written at
their centre; walls (steep faces) are drawn as lines, red where they are taller than 2 units above their foot. Grid
lines every 5 units (labelled); +x right, +z down. --mark draws a cross at world points (the player, a portal)."""
import sys
from PIL import Image, ImageDraw


def main(argv):
    args = [a for a in argv[1:]]
    marks, scale = [], 12
    while "--mark" in args:
        i = args.index("--mark")
        x, z = map(float, args[i + 1].split(","))
        marks.append((x, z))
        del args[i:i + 2]
    actframe = None
    if "--act" in args:
        i = args.index("--act")
        actframe = int(args[i + 1])
        del args[i:i + 2]
    if "--scale" in args:
        i = args.index("--scale")
        scale = int(args[i + 1])
        del args[i:i + 2]
    log, out = args[0], args[1]
    faces = []
    for line in open(log, errors="replace"):
        if not line.startswith("MFC "):
            continue
        p = line.split()
        ids = p[2:6]
        n = tuple(map(float, p[7:10]))
        v = list(map(float, p[11:]))
        faces.append((ids, n, [tuple(v[i:i + 3]) for i in range(0, len(v), 3)]))
    if len(args) >= 6:
        x0, x1, z0, z1 = map(float, args[2:6])
    else:
        xs = [q[0] for _, _, vs in faces for q in vs]
        zs = [q[2] for _, _, vs in faces for q in vs]
        x0, x1, z0, z1 = min(xs), max(xs), min(zs), max(zs)
    W, H = int((x1 - x0) * scale) + 1, int((z1 - z0) * scale) + 1
    img = Image.new("RGB", (W, H), (0, 0, 40))
    d = ImageDraw.Draw(img)
    P = lambda x, z: ((x - x0) * scale, (z - z0) * scale)
    floors = sorted((f for f in faces if f[1][1] > 0.5), key=lambda f: max(q[1] for q in f[2]))
    for ids, n, vs in floors:
        y = sum(q[1] for q in vs) / len(vs)
        g = max(30, min(230, int(40 + y * 14)))
        d.polygon([P(q[0], q[2]) for q in vs], fill=(g, g, g), outline=(g // 2, g // 2, g // 2 + 40))
    for ids, n, vs in faces:
        if abs(n[1]) <= 0.5:
            ys = [q[1] for q in vs]
            col = (255, 60, 60) if max(ys) - min(ys) > 2 else (255, 200, 0)
            if ids[0] != "ff":
                col = (0, 255, 0)
            pts = [P(q[0], q[2]) for q in vs]
            d.line(pts + [pts[0]], fill=col, width=2)
    for ids, n, vs in floors:
        y = sum(q[1] for q in vs) / len(vs)
        cx = sum(q[0] for q in vs) / len(vs)
        cz = sum(q[2] for q in vs) / len(vs)
        if x0 <= cx <= x1 and z0 <= cz <= z1:
            d.text(P(cx, cz), "%.1f" % y, fill=(0, 120, 255))
    for gx in range(int(x0) // 5 * 5, int(x1) + 1, 5):
        d.line([P(gx, z0), P(gx, z1)], fill=(0, 90, 90))
        d.text(P(gx, z0), str(gx), fill=(0, 255, 255))
    for gz in range(int(z0) // 5 * 5, int(z1) + 1, 5):
        d.line([P(x0, gz), P(x1, gz)], fill=(0, 90, 90))
        d.text(P(x0, gz), str(gz), fill=(0, 255, 255))
    if actframe is not None:
        # the actor registry's slots (KHR_TRACE_ACTORS' ACT lines) at the last traced frame up to actframe: blox and
        # people as 1.5-unit squares from above, labelled slot:top, the higher drawn last
        acts, frame = {}, 0
        for line in open(log, errors="replace"):
            if line.startswith("POS "):
                frame = int(line.split()[1])
            elif line.startswith("ACT ") and frame <= actframe:
                q = line.split()
                acts[int(q[1])] = tuple(map(float, q[2:5]))
        for i, (x, y, z) in sorted(acts.items(), key=lambda a: a[1][1]):
            if y < -10:
                continue
            g = max(60, min(255, int(80 + y * 10)))
            d.rectangle([P(x - 0.72, z - 0.72), P(x + 0.72, z + 0.72)], fill=(g // 3, g // 2, g), outline=(255, 255, 255))
            d.text(P(x - 0.65, z - 0.6), "%d" % i, fill=(255, 255, 0))
            d.text(P(x - 0.65, z), "%.1f" % (y + 1.5), fill=(255, 255, 255))
    for x, z in marks:
        cx, cz = P(x, z)
        d.line([(cx - 6, cz - 6), (cx + 6, cz + 6)], fill=(255, 0, 255), width=3)
        d.line([(cx - 6, cz + 6), (cx + 6, cz - 6)], fill=(255, 0, 255), width=3)
    img.save(out)


if __name__ == "__main__":
    main(sys.argv)
