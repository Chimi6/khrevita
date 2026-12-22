#!/usr/bin/env python3
"""An emulated DS as a reference (docs/port/oracle.md): the shared part of tools/oracle.py. `DS` drives the headless
emulator frontend (a separate GPL program outside this repository, built from melonDS's core), `replay` has it draw a
frame the port dumped (KHR_DUMP_STATE, KHR_DUMP_GX). Everything read or written here is game data: keep it under
build/ or docs/generated/."""
import os
import struct
import subprocess
import tempfile
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parent.parent
DEFAULT_ROM = REPO.parent / "Kingdom Hearts - Re-coded (USA) (En,Fr,Es).nds"
DEFAULT_DS = REPO.parent / "references" / "ds-oracle" / "build" / "ds-oracle"
W, H = 256, 192


class DS:
    """A running emulated DS. Frames count from the boot (0 before the first)."""

    def __init__(self, sav=None, rtc=None, interpreter=False):
        exe = Path(os.environ.get("KHR_DS_ORACLE") or DEFAULT_DS)
        if not exe.exists():
            raise SystemExit("%s: not built (docs/port/oracle.md)" % exe)
        cmd = [str(exe), "--rom", str(os.environ.get("KHR_ROM") or DEFAULT_ROM)]
        cmd += ["--sav", str(sav)] if sav else []
        cmd += ["--rtc", rtc] if rtc else []
        cmd += ["--interpreter"] if interpreter else []
        self.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.frame = self.lag = self.save_writes = 0
        self._line()

    def _line(self):
        line = self.p.stdout.readline()
        if not line:
            raise RuntimeError("ds-oracle ended")
        return line.decode().strip()

    def cmd(self, line):
        self.p.stdin.write(line.encode() + b"\n")
        self.p.stdin.flush()
        return self._line()

    def run(self, n=1, keys="-", touch=None):
        """Run n frames with keys ("A+UP", "-" for none) and the stylus held."""
        a = self.cmd("run %d %s%s" % (n, keys, " %d %d" % touch if touch else "")).split()
        if "STOPPED" in a:
            raise RuntimeError("the emulated DS stopped at frame %d" % self.frame)
        self.frame, self.lag, self.save_writes = int(a[1]), int(a[2]), int(a[3])
        self.tracked = [None if w == "-" else bytes.fromhex(w) for w in a[4:]]

    def turns(self, limit, keys):
        """The game's next turns, a keys string each, at most limit frames: [(frame, lag, save writes, tracked)], one per
        frame run. Fewer when a "!" track changes. Far quicker than run(1) on a busy computer."""
        out = []
        for part in self.cmd("turns %d %s" % (limit, " ".join(keys))).split(" ; ")[1:]:
            a = part.split()
            if a[0] == "STOPPED":
                raise RuntimeError("the emulated DS stopped after frame %d" % self.frame)
            out.append((int(a[0]), int(a[1]), int(a[2]), [None if w == "-" else bytes.fromhex(w) for w in a[3:]]))
        return out

    def track(self, *specs):
        """Bytes to read after every run, into `tracked` (None where a pointer leads nowhere): "BASE>OFF>...:LEN" in hex."""
        self.cmd("track " + " ".join(specs))
        self.tracked = [None] * len(specs)

    def shot(self, n=1, keys="-", touch=None):
        """Run n frames and return the last as a (384, 256, 3) array, the upper screen first."""
        size = int(self.cmd("shot %d %s%s" % (n, keys, " %d %d" % touch if touch else "")).split()[1])
        data = np.frombuffer(self.p.stdout.read(size), np.uint8).reshape(2 * H, W, 4)
        self.run(0, keys, touch)  # the counters
        return data[:, :, 2::-1].copy()

    def peek(self, addr, n):
        return bytes.fromhex(self.cmd("peek %x:%x" % (addr, n)))

    def peeks(self, *ranges):
        """Several ranges at once: [(address, length)] -> [bytes]."""
        return [bytes.fromhex(w) for w in self.cmd("peek " + " ".join("%x:%x" % r for r in ranges)).split()]

    def u32(self, addr):
        return struct.unpack("<I", self.peek(addr, 4))[0]

    def poke(self, addr, data):
        if len(data) <= 4096:
            self.cmd("poke %x %s" % (addr, data.hex()))
            return
        with tempfile.NamedTemporaryFile(dir="/dev/shm") as f:
            f.write(data)
            f.flush()
            self.cmd("pokefile %x %s" % (addr, f.name))

    def dump(self, addr, n):
        with tempfile.NamedTemporaryFile(dir="/dev/shm") as f:
            self.cmd("peekfile %x %x %s" % (addr, n, f.name))
            return Path(f.name).read_bytes()

    def save(self, path):
        self.cmd("sav %s" % path)

    def state(self, what, path):
        if self.cmd("state %s %s" % (what, path)) != "OK":
            raise RuntimeError("state %s %s failed" % (what, path))

    def wav(self, path):
        self.cmd("wav %s" % (path or "off"))

    def close(self):
        try:
            self.p.stdin.write(b"quit\n")
            self.p.stdin.close()
        except OSError:
            pass
        self.p.wait()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


# ---------------------------------------------------------------- drawing a dumped frame again

LISTS_AT = 0x02100000
# The ARM9's program: words from LISTS_AT + 4 on, LISTS_AT[0] of them, go to GXFIFO; then wait for the next batch.
FEEDER = [0xE3A00621, 0xE3A04301, 0xE2844B01, 0xE5901000, 0xE3510000, 0x0AFFFFFC, 0xE2802004, 0xE4923004, 0xE5843000,
          0xE2511001, 0x1AFFFFFB, 0xE5801000, 0xEAFFFFF5]
VRAMCNT = [0x240, 0x241, 0x242, 0x243, 0x244, 0x245, 0x246, 0x248, 0x249]
# khr_hw_vram: the engines' BG and OBJ ranges, then the banks in LCDC order
RANGES = [(0x06000000, 0x00000, 0x80000), (0x06200000, 0x80000, 0x20000), (0x06400000, 0xA0000, 0x40000),
          (0x06600000, 0xE0000, 0x20000)]


def read_lists(path):
    """gx_<N>.bin (port/runtime/khr_gxdump.c): [(serial, bytes of command words)]."""
    b = Path(path).read_bytes()
    magic, n = struct.unpack_from("<4sI", b)
    if magic != b"KGX1":
        raise ValueError("%s: not a KHR_DUMP_GX file" % path)
    at, out = 8, []
    for _ in range(n):
        serial, count = struct.unpack_from("<II", b, at)
        out.append((serial, b[at + 8:at + 8 + 4 * count]))
        at += 8 + 4 * count
    return out


class Replayer:
    """A DS whose game never starts: it draws the frames the port dumped."""

    def __init__(self):
        self.ds = DS()
        rom = os.environ.get("KHR_ROM") or DEFAULT_ROM
        with open(rom, "rb") as f:
            head = f.read(0x40)
        entry9, entry7 = struct.unpack_from("<I", head, 0x24)[0], struct.unpack_from("<I", head, 0x34)[0]
        self.ds.poke(LISTS_AT, bytes(4))
        self.ds.poke(entry7, struct.pack("<I", 0xEAFFFFFE))
        self.ds.poke(entry9, struct.pack("<%dI" % len(FEEDER), *FEEDER))
        self.ds.run(2)

    def draw(self, state, lists):
        """The picture of a state_<N>.bin (bytes) and its gx_<N>.bin lists."""
        ds = self.ds
        io, pal, oam, vram = state[:0x4000], state[0x4000:0x4800], state[0x4800:0x5000], state[0x5000:]
        ds.poke(0x04000304, io[0x304:0x306] + b"\0\0")
        ds.poke(0x04000304, struct.pack("<I", struct.unpack("<H", io[0x304:0x306])[0] | 0x20F))
        for r in VRAMCNT:
            ds.cmd("poke %x 80" % (0x04000000 + r))
        ds.poke(0x06800000, vram[0x100000:0x100000 + 0xA4000])
        for r in VRAMCNT:
            ds.cmd("poke %x %02x" % (0x04000000 + r, io[r]))
        for addr, off, size in RANGES:
            # from the top down: a small bank is mirrored above its place, so its own page is written last
            for page in range(size - 0x4000, -1, -0x4000):
                ds.poke(addr + page, vram[off + page:off + page + 0x4000])
        ds.poke(0x05000000, pal)
        ds.poke(0x07000000, oam)
        for engine in (0x0000, 0x1000):
            ds.poke(0x04000000 + engine, io[engine:engine + 4])
            ds.poke(0x04000008 + engine, io[engine + 8:engine + 0x56])
            ds.poke(0x0400006C + engine, io[engine + 0x6C:engine + 0x6E])
        ds.poke(0x04000060, io[0x60:0x62])
        ds.poke(0x04000330, io[0x330:0x3C0])
        for _, words in lists:
            ds.poke(LISTS_AT + 4, words)
            ds.poke(LISTS_AT, struct.pack("<I", len(words) // 4))
            for _ in range(8):  # one VBlank a list, more if the DS cannot draw it in time
                ds.run(1)
                if ds.u32(LISTS_AT) == 0:
                    break
        return ds.shot(4)


def read_ppm(path):
    b = Path(path).read_bytes()
    parts = b.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return np.frombuffer(parts[3], np.uint8).reshape(h, w, 3)


def difference(a, b):
    """Per pixel, the largest channel difference in the DS's 6-bit steps (0-63)."""
    return np.abs((a >> 2).astype(int) - (b >> 2).astype(int)).max(axis=2)
