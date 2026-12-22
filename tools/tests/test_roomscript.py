import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import roomscript  # noqa: E402


def command(module, cmd, *words):
    return struct.pack("<BBH", module, cmd, 1 + len(words)) + struct.pack("<%dI" % len(words), *words)


def test_listing():
    body = (command(0, 0, 4, 8 << 16 | 0x3300, 1, 12) + command(0, 5, 4, 0x40) + command(2, 0x10, 0x10, 0xffffe000)
            + command(2, 0x0b, 2, 0) + command(0, 3))
    pool = b"ab\0\0" + struct.pack("<HIIHIIHH", 0, 4, 1 << 16 | 0x3881, 0, 1, 1, 7, 15)
    code = struct.pack("<I", 4 + len(body)) + body + pool
    assert list(roomscript.listing(code)) == [
        "    0 00:00 bit0x3300/8 12", "   14 00:05 unless (bit0x3881/1 1 ==) goto 40", "   20 02:10 -2.00",
        '   2c 02:0b "ab"', "   38 00:03 "]


def test_still():
    import areasweep
    walk = "".join("POS %d %.1f 0.0 0.0 up\n" % (f, x) for f, x in zip(range(6000, 9000, 10), [0, 0.5] * 150))
    stand = "".join("POS %d %.1f 0.0 0.0 up\n" % (f, 9 * (f > 7000)) for f in range(6000, 9000, 10))
    assert not areasweep.still(walk, 5000) and areasweep.still(stand, 5000)
