import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import areasweep  # noqa: E402
import coverage  # noqa: E402


def lz(text):
    """An LZ10 block of literals only."""
    out = bytearray(b"\x10" + len(text).to_bytes(3, "little"))
    for i in range(0, len(text), 8):
        out += b"\0" + text[i:i + 8]
    return bytes(out)


def container(files):
    n = len(files)
    even = (n + 1) // 2 * 2
    blobs, offsets, at = b"", [], 0
    for _, data in files:
        offsets.append(at)
        blobs += data.ljust((len(data) + 0x1ff) // 0x200 * 0x200, b"\0")
        at = len(blobs) // 0x200
    head = struct.pack("<2sHIII", b"P2", 0x8000 | n, 0, 0, 0x200) [:16]
    head += struct.pack("<%dH" % even, *offsets, *[0] * (even - n))
    head += struct.pack("<%dI" % n, *[0x80000000 | len(d) for _, d in files])
    head += b"".join(name.encode().ljust(8, b"\0") for name, _ in files)
    return head.ljust(0x200, b"\0") + blobs


def test_unpack_copies_and_literals():
    # "ab", then a copy of 4 from 2 back
    assert areasweep.unpack(b"\x10\x06\0\0" + b"\x20" + b"ab" + b"\x10\x01") == b"ababab"


def test_entries_names_steps_and_events():
    command = struct.pack("<4I", 4, 8 << 16 | 0x3300, 1, 7)
    expression = struct.pack("<HIIHII", 0, 4, 8 << 16 | 0x361d, 0, 1, 12) + b"\x07\0"
    data = container([("3.Z", lz(command + expression)), ("_s.Z", lz(b"nothing")), ("40.Z", lz(b"\0" * 8))])
    assert areasweep.entries(data) == {3: ({7}, {12}), 40: (set(), set())}


def test_random_buttons_repeat_for_a_seed():
    a = areasweep.buttons(2500, 6000, "random", "100_1")
    assert a == areasweep.buttons(2500, 6000, "random", "100_1") != areasweep.buttons(2500, 6000, "random", "100_2")


def test_coverage_totals():
    rows = [(1, "arm9", 0x02000000, 16, "a"), (0, "arm9", 0x02000010, 48, "b"), (2, "ov001", 0x02060000, 8, "c")]
    assert coverage.totals(rows, bytearray([1, 0, 1])) == {"arm9": [1, 2, 16, 64], "ov001": [1, 1, 8, 8]}
