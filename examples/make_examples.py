#!/usr/bin/env python3
"""Draws and writes what the example mods hold (examples/mods/): everything in them is made here, by arithmetic; nothing
comes from the game. The names say what they stand in for (docs/mods.md)."""
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
from modkit.image import png  # noqa: E402

HERE = Path(__file__).resolve().parent / "mods"


def write(path, data):
    path = HERE / path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def crate(side=128):
    """A wooden crate: planks, a frame, a painted star. Four times the 32 x 32 texture it replaces."""
    px = bytearray()
    for y in range(side):
        for x in range(side):
            u, v = x / side, y / side
            grain = 0.06 * math.sin(40 * v + 5 * math.sin(9 * u + 23 * math.floor(v * 5)))
            c = [0.72 + grain, 0.47 + grain, 0.22 + grain * 0.7]
            if (v * 5) % 1 < 0.05:
                c = [k * 0.45 for k in c]
            edge = min(u, v, 1 - u, 1 - v)
            if edge < 0.09:
                c = [0.45 + grain, 0.27 + grain, 0.12]
                if edge > 0.078 or edge < 0.012:
                    c = [0.2, 0.11, 0.05]
            a, r = math.atan2(v - 0.5, u - 0.5) + math.pi / 2, math.hypot(u - 0.5, v - 0.5)
            t = abs(((a / (2 * math.pi) * 5) % 1) - 0.5) * 2  # 1 at a point of the star, 0 between two
            if r < 0.13 + 0.17 * t ** 1.4:
                c = [0.95, 0.85 - r, 0.15]
            px += bytes(max(0, min(255, int(k * 255))) for k in c) + b"\xff"
    return png(side, side, bytes(px))


def night(w=320, h=192):
    """Hills under a moon, for a 256-colour picture with a palette of its own."""
    colours = [(int(10 + i * 0.6), int(14 + i * 0.8), int(50 + i * 1.1)) for i in range(96)]  # 0-95 the sky
    colours += [(20, 60 + i * 3, 50 + i) for i in range(32)]  # 96-127 the hills
    colours += [(255, 250, 205), (255, 255, 255)]
    colours += [(0, 0, 0)] * (256 - len(colours))
    out = bytearray()
    for y in range(h):
        for x in range(w):
            c = min(95, y * 95 // h)
            if (x * 7919 + y * 104729) % 997 < 3 and y < 110:
                c = 129
            if math.hypot(x - 190, y - 45) < 24:
                c = 128
            for k, base in enumerate((120, 140, 162)):
                top = base + 14 * math.sin(x / (31 - 6 * k) + 2 * k)
                if y > top:
                    c = 96 + min(31, k * 9 + int(y - top) // 6)
            out.append(c)
    return png(w, h, bytes(out), colours)


def wav(samples, rate, loop=None):
    data = struct.pack("<%dh" % len(samples), *samples)
    body = b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    if loop:
        body += b"smpl" + struct.pack("<I9I6I", 60, 0, 0, 1000000000 // rate, 60, 0, 0, 0, 1, 0, 0, 0, loop[0], loop[1] - 1, 0, 0)
    body += b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", 4 + len(body)) + b"WAVE" + body


def tune(rate=11025):
    """Sixteen notes of plain bell tones, looping."""
    step = rate // 4
    notes = (0, 4, 7, 12, 7, 4, 0, -5, -3, 2, 5, 9, 5, 2, -3, -5)
    out = [0.0] * (step * len(notes))
    for i, n in enumerate(notes):
        f = 392 * 2 ** (n / 12)
        for k in range(step * 3):  # a note rings on into the next ones, round the loop
            t = k / rate
            v = math.exp(-5 * t) * (math.sin(2 * math.pi * f * t) + 0.3 * math.sin(6 * math.pi * f * t))
            out[(i * step + k) % len(out)] += v * min(1, k / 40)
    return wav([int(9000 * v) for v in out], rate, (0, len(out)))


def blip(rate=22050):
    """A short rising blip."""
    n = rate // 12
    return wav([int(12000 * math.sin(2 * math.pi * (600 + 5000 * k / rate) * k / rate) * (1 - k / n)) for k in range(n)], rate)


def main():
    write("Example Texture/textures/crate-c5cb1284_06b650e9.png", crate())
    write("Example Picture/graphics/ev/2D/bg.p2#0/chr/0.png", night())
    write("Example Sound/sounds/seq/Ttown_F.wav", tune())
    write("Example Sound/sounds/seqarc/COMMON/se_cmn_click.wav", blip())


if __name__ == "__main__":
    main()
