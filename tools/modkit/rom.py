"""The ROM's files: the file table, "P2" containers and the DS's LZ (the C side: port/mods/khr_mods_rom.c)."""
import mmap
import struct


def lz_decode(d):
    """LZ 0x10 or 0x11; raises ValueError when the stream is not valid."""
    try:
        kind = d[0]
        if kind not in (0x10, 0x11):
            raise ValueError("no LZ stream")
        n, p = int.from_bytes(d[1:4], "little"), 4
        if n == 0:
            n, p = int.from_bytes(d[4:8], "little"), 8
        if not 0 < n <= 0x4000000:
            raise ValueError("no LZ stream")
        out = bytearray()
        while len(out) < n:
            flags = d[p]
            p += 1
            if flags == 0 and n - len(out) >= 8:
                part = d[p:p + 8]
                if len(part) < 8:
                    raise ValueError("LZ stream cut short")
                out += part
                p += 8
                continue
            for bit in range(8):
                if len(out) >= n:
                    break
                if not flags & (0x80 >> bit):
                    out.append(d[p])
                    p += 1
                    continue
                high = d[p] >> 4
                if kind == 0x10:
                    length = high + 3
                elif high == 0:
                    length = ((d[p] & 15) << 4 | d[p + 1] >> 4) + 0x11
                    p += 1
                elif high == 1:
                    length = ((d[p] & 15) << 12 | d[p + 1] << 4 | d[p + 2] >> 4) + 0x111
                    p += 2
                else:
                    length = high + 1
                back = ((d[p] & 15) << 8 | d[p + 1]) + 1
                p += 2
                if back > len(out) or length > n - len(out):
                    raise ValueError("LZ stream damaged")
                if back >= length:
                    out += out[-back:len(out) - back + length]
                else:
                    piece = bytes(out[-back:])
                    out += (piece * (length // back + 1))[:length]
        return bytes(out)
    except IndexError:
        raise ValueError("LZ stream cut short") from None


class Pack:
    """A container's entries: (offset, size, compressed)."""

    def __init__(self, data):
        flags, = struct.unpack_from("<H", data, 2)
        self.count = flags & 0x1ff
        self.flags = flags
        self.data, = struct.unpack_from("<I", data, 12)
        sizes = 0x10 + (self.count + 1) // 2 * 4
        if sizes + self.count * 4 > len(data):
            raise ValueError("container's table cut short")
        self.entries = []
        for i in range(self.count):
            sector, = struct.unpack_from("<H", data, 0x10 + i * 2)
            size, = struct.unpack_from("<I", data, sizes + i * 4)
            at = self.data + sector * 512
            if (size & 0x7fffffff) and at + (size & 0x7fffffff) > len(data):
                raise ValueError("container's entry %d is outside it" % i)
            self.entries.append((at, size & 0x7fffffff, size >> 31))


def open_pack(data):
    if data[:2] != b"P2" or len(data) < 16:
        return None
    try:
        return Pack(data)
    except (ValueError, struct.error):
        return None


class Rom:
    """names: file id -> path (overlays have none); find() is case-blind, as the port."""

    def __init__(self, path):
        with open(path, "rb") as f:
            self.d = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        fnt, fnt_size, fat, fat_size = struct.unpack_from("<4I", self.d, 0x40)
        if fat + fat_size > len(self.d) or fnt + fnt_size > len(self.d):
            raise ValueError("%s is no DS ROM" % path)
        self.fat = [struct.unpack_from("<2I", self.d, fat + i * 8) for i in range(fat_size // 8)]
        self.names = {}
        self._folder(self.d[fnt:fnt + fnt_size], 0xf000, "")
        self.ids = {n.lower(): i for i, n in self.names.items()}

    def _folder(self, t, folder, before):
        p, i = struct.unpack_from("<IH", t, (folder & 0xfff) * 8)
        while t[p]:
            n = t[p] & 0x7f
            name = t[p + 1:p + 1 + n].decode("latin-1")
            if t[p] & 0x80:
                self._folder(t, struct.unpack_from("<H", t, p + 1 + n)[0], before + name + "/")
                p += 3 + n
            else:
                self.names[i] = before + name
                i += 1
                p += 1 + n

    def find(self, name):
        return self.ids.get(name.lower())

    def raw(self, i):
        return self.d[self.fat[i][0]:self.fat[i][1]]

    def files(self):
        return sorted(self.names.items(), key=lambda x: x[1].lower())

    def parts(self, i):
        """The file decoded, as (entry or None, bytes, compressed)."""
        data = self.raw(i)
        pack = open_pack(data)
        if pack:
            for k, (at, size, lz) in enumerate(pack.entries):
                part = data[at:at + size]
                yield k, lz_decode(part) if lz and size else part, bool(lz)
        elif self.names[i].lower().endswith(".z"):
            yield None, lz_decode(data), True
        else:
            yield None, data, False

    def part(self, i, entry):
        for k, data, lz in self.parts(i):
            if k == entry:
                return data
        return None


MAGIC = {b"BTX0": ".nsbtx", b"BMD0": ".nsbmd", b"BCA0": ".nsbca", b"BTP0": ".nsbtp", b"BTA0": ".nsbta", b"BMA0": ".nsbma",
         b"BVA0": ".nsbva", b"RGCN": ".ncgr", b"RLCN": ".nclr", b"RCSN": ".nscr", b"RECN": ".ncer", b"RNAN": ".nanr",
         b"RTFN": ".nftr", b"KAPH": ".kaph", b"CAKP": ".cakp", b"D2KP": ".d2kp", b"SDAT": ".sdat", b"MODS": ".mods"}
