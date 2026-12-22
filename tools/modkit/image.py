"""3D textures and 2D tile sheets out of the game's files, and the PNG files themselves. The texture numbers are
those of port/mods/khr_mods_tex.c."""
import struct
import zlib

BITS = (0, 8, 2, 4, 8, 2, 8, 16)


def _chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def png(width, height, rows, palette=None):
    """rows: bytes, RGBA or (with a palette of (r, g, b)) one number a pixel."""
    step = width * (1 if palette else 4)
    raw = b"".join(b"\0" + rows[y * step:y * step + step] for y in range(height))
    out = b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", struct.pack(">2I5B", width, height, 8, 3 if palette else 6, 0, 0, 0))
    if palette:
        out += _chunk(b"PLTE", b"".join(bytes(c) for c in palette))
    return out + _chunk(b"IDAT", zlib.compress(raw, 6)) + _chunk(b"IEND", b"")


def png_info(path):
    """(width, height, colour type) of a PNG whose chunks and pixels are whole; ValueError says what is wrong."""
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("is no PNG")
    at, head, data, palette = 8, None, b"", False
    while at + 12 <= len(d):
        n, kind = struct.unpack_from(">I4s", d, at)
        body = d[at + 8:at + 8 + n]
        if len(body) < n or at + 12 + n > len(d):
            raise ValueError("is cut short")
        if struct.unpack_from(">I", d, at + 8 + n)[0] != zlib.crc32(kind + body):
            raise ValueError("is damaged")
        if kind == b"IHDR":
            head = struct.unpack(">2I5B", body)
        elif kind == b"IDAT":
            data += body
        elif kind == b"PLTE":
            palette = True
        elif kind == b"IEND":
            break
        at += 12 + n
    else:
        raise ValueError("is cut short")
    if not head:
        raise ValueError("is damaged")
    try:
        zlib.decompress(data)
    except zlib.error:
        raise ValueError("is damaged") from None
    if head[3] == 3 and not palette:
        raise ValueError("has no palette")
    return head[0], head[1], head[3]


def _rgb(c):
    def wide(v):
        return (v * 2 + 1) * 255 // 63 if v else 0
    return bytes((wide(c & 31), wide(c >> 5 & 31), wide(c >> 10 & 31)))


def _dictionary(d, at, size):
    """NITRO's name table: [(name, the entry's bytes)]."""
    n = d[at + 1]
    entries = at + struct.unpack_from("<H", d, at + 6)[0]
    unit, names = struct.unpack_from("<2H", d, entries)
    out = []
    for i in range(n):
        name = d[entries + names + i * 16:entries + names + i * 16 + 16].split(b"\0")[0].decode("latin-1")
        out.append((name, d[entries + 4 + i * unit:entries + 4 + i * unit + size]))
    return out


class Textures:
    """A TEX0 block."""

    def __init__(self, d):
        self.d = d
        tex, info, off4, idx4 = (struct.unpack_from("<I", d, o)[0] for o in (0x14, 0x14, 0x24, 0x28))
        pal_dict, pal = struct.unpack_from("<2I", d, 0x34)
        self.tex, self.off4, self.idx4, self.pal = tex, off4, idx4, pal
        self.pal_end = min(len(d), pal + (struct.unpack_from("<I", d, 0x30)[0] & 0xffff) * 8)
        self.textures = [(n, struct.unpack("<I", e)[0]) for n, e in _dictionary(d, struct.unpack_from("<H", d, 0xe)[0], 4)]
        self.palettes = [(n, struct.unpack("<H", e)[0] * 8) for n, e in _dictionary(d, pal_dict & 0xffff, 2)]

    def _colours(self, at, n):
        part = self.d[self.pal + at:self.pal + at + n * 2]
        part += b"\0" * (n * 2 - len(part))
        return [c & 0x7fff for c in struct.unpack("<%dH" % n, part)]

    def picture(self, param, palette):
        """(texels, palette, width, height, RGBA) for a texture with the palette at that place, None when it is not
        a picture."""
        fmt, w, h = param >> 26 & 7, 8 << (param >> 20 & 7), 8 << (param >> 23 & 7)
        clear = param >> 29 & 1 if 2 <= fmt <= 4 else 0
        if fmt == 0:
            return None
        size = w * h * BITS[fmt] // 8
        base = (self.off4 if fmt == 5 else self.tex) + (param & 0xffff) * 8
        t = self.d[base:base + size]
        if len(t) < size:
            return None
        head = bytes((fmt, param >> 20 & 7, param >> 23 & 7, clear))
        ident = zlib.crc32(t, zlib.crc32(head))
        if fmt == 5:
            infos = self.d[self.idx4 + (param & 0xffff) * 4:][:size // 2]
            return self._blocks(t, infos, zlib.crc32(infos, ident), palette, w, h)
        if fmt == 7:
            px = []
            for v, in struct.iter_unpack("<H", t):
                px.append(_rgb(v) + (b"\xff" if v & 0x8000 else b"\0"))
            return ident, 0, w, h, b"".join(px)
        if fmt == 2:
            t = b"".join(bytes((v & 3, v >> 2 & 3, v >> 4 & 3, v >> 6)) for v in t)
        elif fmt == 3:
            t = b"".join(bytes((v & 15, v >> 4)) for v in t)
        n = {1: 32, 2: 4, 3: 16, 4: 256, 6: 8}[fmt]
        if fmt == 2:
            palette //= 1
        colours = self._colours(palette, n)
        mask = 31 if fmt == 1 else 7 if fmt == 6 else 255
        used = sorted({v & mask for v in set(t)})
        pal_id = zlib.crc32(b"".join(struct.pack("<H", colours[i]) for i in used if i >= clear))
        rgb = [_rgb(c) for c in colours]
        table = []
        for v in range(256):
            if fmt == 1:
                a3 = v >> 5
                table.append(rgb[v & 31] + bytes(((a3 * 4 + a3 // 2) * 255 // 31,)))
            elif fmt == 6:
                table.append(rgb[v & 7] + bytes(((v >> 3) * 255 // 31,)))
            elif v < n:
                table.append(b"\0\0\0\0" if clear and v == 0 else rgb[v] + b"\xff")
        return ident, pal_id if any(i >= clear for i in used) else 0, w, h, b"".join(map(table.__getitem__, t))

    def _blocks(self, t, infos, ident, palette, w, h):
        rows = [[None] * (w // 4) for _ in range(h)]
        pal_id, cache = 0, {}
        d, pal = self.d, self.pal + palette
        for i, ((texels,), (info,)) in enumerate(zip(struct.iter_unpack("<I", t), struct.iter_unpack("<H", infos))):
            got = cache.get((texels, info))
            if got is None:
                mode, at = info >> 14, pal + (info & 0x3fff) * 4
                raw = d[at:at + 8]
                raw += b"\0" * (8 - len(raw))
                c = [v & 0x7fff for v in struct.unpack("<4H", raw)]
                idx = [texels >> k & 3 for k in range(0, 32, 2)]
                used = set(idx)
                if mode == 0:
                    used.discard(3)
                elif mode == 1:
                    used = (used & {0, 1}) | ({0, 1} if 2 in used else set())
                elif mode == 3:
                    used = (used & {0, 1}) | ({0, 1} if used & {2, 3} else set())
                ids = b"".join(struct.pack("<H", c[k]) for k in sorted(used))

                def mix(a, b):
                    return sum((((c[0] >> s & 31) * a + (c[1] >> s & 31) * b) // (a + b)) << s for s in (0, 5, 10))
                four = {0: c[:3] + [None], 1: c[:2] + [mix(1, 1), None], 2: c, 3: c[:2] + [mix(5, 3), mix(3, 5)]}[mode]
                four = [b"\0\0\0\0" if v is None else _rgb(v) + b"\xff" for v in four]
                got = cache[(texels, info)] = ids, [b"".join(four[v] for v in idx[y * 4:y * 4 + 4]) for y in range(4)]
            pal_id = zlib.crc32(got[0], pal_id)
            by, bx = divmod(i, w // 4)
            for y in range(4):
                rows[by * 4 + y][bx] = got[1][y]
        return ident, pal_id, w, h, b"".join(b"".join(r) for r in rows)


def textures(data):
    """The TEX0 blocks inside a decoded file, wherever its containers put them."""
    at = 0
    while True:
        at = data.find(b"TEX0", at)
        if at < 0:
            return
        size = int.from_bytes(data[at + 4:at + 8], "little")
        if at % 4 == 0 and 0x3c <= size <= len(data) - at:
            try:
                yield Textures(data[at:at + size])
            except (struct.error, IndexError):
                pass
        at += 4


def pairs(t):
    """A block's textures each with the palettes it is likely drawn with: the ones named after it, else, when there
    are few, all. (The materials pair them; a texture drawn otherwise comes out of KHR_TEX_DUMP.)"""
    for name, param in t.textures:
        if (param >> 26 & 7) == 7 or not t.palettes:
            yield name, param, "", 0
            continue
        own = [p for p in t.palettes if p[0] == name or p[0] == name + "_pl" or p[0].startswith(name + "_")]
        if not own:
            own = [p for p in t.palettes if len(p[0]) > 3 and name.startswith(p[0].replace("_pl", ""))]
        if not own:
            own = t.palettes if len(t.palettes) <= 8 else t.palettes[:1]
        for p in own:
            yield name, param, p[0], p[1]


def sheets(data):
    """A file's tile sheets: (number, width, height, one number a pixel, palette)."""
    palette, at = None, data.find(b"RLCN")
    if at >= 0 and data[at + 0x10:at + 0x14] == b"TTLP":
        size, place = struct.unpack_from("<2I", data, at + 0x20)
        n = min(256, size // 2)
        start = at + 0x18 + place
        part = data[start:start + n * 2]
        palette = [_rgb(c) for c, in struct.iter_unpack("<H", part[:len(part) // 2 * 2])]
    n, at = 0, 0
    while True:
        at = data.find(b"RGCN", at)
        if at < 0 or at + 0x30 > len(data):
            return
        if at % 4 or data[at + 0x10:at + 0x14] != b"RAHC":
            at += 4
            continue
        columns, depth = struct.unpack_from("<HI", data, at + 0x1a)
        linear = data[at + 0x24] & 1
        size, place = struct.unpack_from("<2I", data, at + 0x28)
        start = at + 0x18 + place
        t = data[start:start + size]
        wide = 8 if depth == 4 else 4
        if wide == 4:
            t = b"".join(bytes((v & 15, v >> 4)) for v in t)
        tiles = len(t) // 64
        if columns in (0, 0xffff) or tiles % columns:
            columns = min(max(tiles, 1), 32)
        lines = (tiles + columns - 1) // columns
        out = bytearray(columns * 8 * lines * 8)
        if linear:
            out[:len(t)] = t
        else:
            for i in range(tiles):
                y0, x0 = divmod(i, columns)
                for y in range(8):
                    p = (y0 * 8 + y) * columns * 8 + x0 * 8
                    out[p:p + 8] = t[i * 64 + y * 8:i * 64 + y * 8 + 8]
        colours = list(palette or [])[:256]
        colours += [bytes((i, i, i)) for i in range(len(colours), 256)]
        if tiles:
            yield n, columns * 8, lines * 8, bytes(out), colours
        n += 1
        at += 4
