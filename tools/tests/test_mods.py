"""tools/mods.py and tools/modkit on made-up files (no game data)."""
import struct
import zlib

import pytest

from tools import mods
from tools.modkit import image, rom, text


def lz_plain(data):
    out = bytearray(struct.pack("<I", 0x11 | len(data) << 8))
    for i in range(0, len(data), 8):
        out += b"\0" + data[i:i + 8]
    return bytes(out)


def lines(*texts):
    out = struct.pack("<2I", 8, len(texts))
    for t in texts:
        b = t.encode("utf-16le") + b"\0\0"
        out += struct.pack("<I", len(b) + 4) + b
    return out


def pack(parts):
    n = len(parts)
    table = (n + 1) // 2 * 4
    head = bytearray(0x200)
    struct.pack_into("<HHIII", head, 0, 0x3250, n, 0, 0, 0x200)
    body = b""
    for i, (data, lz) in enumerate(parts):
        d = lz_plain(data) if lz else data
        struct.pack_into("<H", head, 0x10 + i * 2, len(body) // 512)
        struct.pack_into("<I", head, 0x10 + table + i * 4, len(d) | lz << 31)
        body += d + b"\0" * (-len(d) % 512)
    return bytes(head) + body


@pytest.fixture
def card(tmp_path):
    files = [("menu.s.z", lz_plain(lines("One", "Two\nlines", "\x01x"))), ("box.p2", pack([(b"BTX0" + bytes(60), 1), (bytes(range(64)), 0)]))]
    fnt = struct.pack("<IHH", 8, 0, 1) + b"".join(bytes([len(n)]) + n.encode() for n, _ in files) + b"\0"
    d = bytearray(0x1000)
    fat = b""
    for _, data in files:
        fat += struct.pack("<2I", len(d), len(d) + len(data))
        d += data + b"\0" * (-len(data) % 512)
    d[0x200:0x200 + len(fnt)] = fnt
    d[0x400:0x400 + len(fat)] = fat
    struct.pack_into("<4I", d, 0x40, 0x200, len(fnt), 0x400, len(fat))
    path = tmp_path / "card.nds"
    path.write_bytes(d)
    return str(path)


def make(folder, files):
    for name, data in files.items():
        p = folder / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data if isinstance(data, bytes) else data.encode())
    return folder


INI = "name = A\nauthor = B\nversion = 1\ndescription = C\norder = 2\n"


def test_lz_with_repeats_and_damage():
    # "abcabcabcabc": three plain bytes, then nine from three back (0x11's short form)
    stream = bytes((0x11, 12, 0, 0, 0x10)) + b"abc" + bytes((0x80, 0x02))
    assert rom.lz_decode(stream) == b"abcabcabcabc"
    for bad in (stream[:-1], b"\x12" + stream[1:], bytes((0x11, 12, 0, 0, 0x80, 0x80, 0x02))):
        with pytest.raises(ValueError):
            rom.lz_decode(bad)


def test_dump_writes_what_check_accepts(card, tmp_path, capsys):
    out = tmp_path / "dump"
    assert mods.main(["dump", "--rom", card, "--out", str(out)]) == 0
    assert (out / "files/menu.s.z").read_bytes() == lines("One", "Two\nlines", "\x01x")
    assert (out / "files/box.p2#0.nsbtx").exists() and (out / "files/box.p2#1.bin").exists()
    assert "1 = Two\\nlines\n2 = {1}x\n" in (out / "text/menu.s.z.txt").read_text()
    mod = make(tmp_path / "Mine", {"mod.ini": INI, "files/menu.s.z": (out / "files/menu.s.z").read_bytes(),
                                   "text/menu.s.z.txt": "0 = Uno\n"})
    rep, _ = mods.check(mod, card)
    assert rep.errors == 0


@pytest.mark.parametrize("name,data,says", [
    ("files/none.bin", "x", "no file"),
    ("files/box.p2#9", "x", "entries 0 to 1"),
    ("files/box.p2#1", "short", "shorter than the original"),
    ("files/box.p2#0", "BMD0" + "x" * 90, "not the kind"),
    ("text/menu.s.z.txt", "9 = x\n", "no text \"9\""),
    ("text/menu.s.z.txt", "0 = " + "x" * 40, "too long"),
    ("text/menu.s.z.txt", "0 = {xyz}\n", "'\\'"),
    ("text/menu.s.z.txt", b"0 = \xff\n", "not UTF-8"),
    ("textures/wall.png", "x", "must end in its number"),
    ("textures/wall-00112233.png", "x", "is no PNG"),
    ("graphics/box.p2#1/0.png", "x", "chr/<number>.png"),
    ("sounds/seq/a.mp3", "x", "a .wav or an .ogg"),
    ("stuff/a.txt", "x", "is not in files"),
    ("mod.ini", "order = first", "order must be a number"),
])
def test_check_names_the_mistake(card, tmp_path, capsys, name, data, says):
    files = {"mod.ini": INI}
    files[name] = data
    rep, _ = mods.check(make(tmp_path / "Bad", files), card)
    assert rep.errors >= 1
    assert says in capsys.readouterr().out


def test_links_are_refused(card, tmp_path, capsys):
    mod = make(tmp_path / "L", {"mod.ini": INI})
    (tmp_path / "secret").write_text("x")
    (mod / "files").mkdir()
    (mod / "files/box.p2").symlink_to(tmp_path / "secret")
    rep, _ = mods.check(mod, card)
    assert rep.errors == 1 and "is a link" in capsys.readouterr().out


def test_pack(card, tmp_path):
    import zipfile
    mod = make(tmp_path / "My mod", {"mod.ini": INI, "text/menu.s.z.txt": "0 = Uno\n", ".git/x": "x"})
    out = tmp_path / "o.zip"
    assert mods.main(["pack", str(mod), "--rom", card, "--out", str(out)]) == 0
    assert sorted(zipfile.ZipFile(out).namelist()) == ["My mod/mod.ini", "My mod/text/menu.s.z.txt"]
    (mod / "text/menu.s.z.txt").write_text("77 = x\n")
    out.unlink()
    assert mods.main(["pack", str(mod), "--rom", card, "--out", str(out)]) == 1 and not out.exists()


def script(texts):
    """A script with one text table: a command naming it, then the pool."""
    pool, cells = b"", []
    for t in texts:
        cells.append(0xffffffff if t is None else len(pool))
        if t is not None:
            pool += t + b"\0"
    pool += b"\0" * (-len(pool) % 4)
    code = struct.pack("<4I", 16, 0x30000 | 0x501, 0x40, len(pool))
    return code + pool + struct.pack("<7I", *cells)


def test_event_texts():
    d = script([None, b"Hi\x03\xff!\n\xe3\x8c\x83", b"Salut", None, None, None, None])
    assert text.read("ev/EV_W01.p2", 3, d) == [("0.en", "Hi{3}{FF}!\\n\u3303", 9), ("0.fr", "Salut", 5)]
    assert text.read("other.p2", 3, d) is None


def test_texture_numbers_do_not_depend_on_unused_colours():
    def tex0(palette):
        d = bytearray(0x3c + 40 + 40 + 64 + 32)
        d[0:4] = b"TEX0"
        struct.pack_into("<I", d, 4, len(d))
        td, pd, data = 0x3c, 0x3c + 40, 0x3c + 80
        struct.pack_into("<H", d, 0xe, td)
        struct.pack_into("<I", d, 0x14, data)
        struct.pack_into("<I", d, 0x30, 4)
        struct.pack_into("<2I", d, 0x34, pd, data + 64)
        for at, name, entry in ((td, b"wall", struct.pack("<I", 3 << 26)), (pd, b"wall_pl", struct.pack("<H", 0))):
            struct.pack_into("<BBHHH", d, at, 0, 1, 40, 8, 12)
            struct.pack_into("<HH", d, at + 12, 4, 8)
            d[at + 16:at + 16 + len(entry)] = entry
            d[at + 20:at + 20 + len(name)] = name
        d[data:data + 32] = b"\x21" * 32  # colours 1 and 2
        struct.pack_into("<16H", d, data + 64, *palette)
        return bytes(d)
    base = [0, 31, 31 << 5] + [0] * 13
    one, = image.textures(b"\0" * 8 + tex0(base))
    (name, param, pal, at), = image.pairs(one)
    got = one.picture(param, at)
    assert (name, pal) == ("wall", "wall_pl") and got[2:4] == (8, 8) and got[4][:8] == b"\xff\0\0\xff\0\xff\0\xff"
    assert got[0] == zlib.crc32(b"\x21" * 32, zlib.crc32(b"\3\0\0\0"))
    other, = image.textures(tex0(base[:3] + [99] * 13))
    assert other.picture(param, at)[:2] == got[:2]
    third, = image.textures(tex0([0, 30] + base[2:]))
    assert third.picture(param, at)[0] == got[0] and third.picture(param, at)[1] != got[1]


def test_png_damage(tmp_path):
    p = tmp_path / "a.png"
    good = image.png(8, 8, bytes(256))
    p.write_bytes(good)
    assert image.png_info(p) == (8, 8, 6)
    for bad in (good[:-20], good[:50] + b"\x55" + good[51:], b"GIF89a"):
        p.write_bytes(bad)
        with pytest.raises(ValueError):
            image.png_info(p)


def test_examples_have_no_mistakes():
    folder = mods.REPO / "examples" / "mods"
    for mod in sorted(folder.iterdir()):
        rep, files = mods.check(mod, None)
        assert rep.errors == 0 and len(files) > 1, mod
