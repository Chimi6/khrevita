import hashlib
import struct
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import savedit as S  # noqa: E402


def blank_save(payload=None):
    """A save file with slot 1 filled (no game data: an empty payload with a bare matrix)."""
    data = bytearray(payload or bytes(S.DATA_SIZE))
    if payload is None:
        data[S.CELLS:S.CELLS + S.CELL_COUNT] = b"\xff" * S.CELL_COUNT
    raw = bytearray(S.FILE_SIZE)
    raw[:0x20] = S.SIGNATURE
    save = S.Save(raw)
    save.slots[0] = S.Slot(data)
    save.store(0)
    return save


def test_bits_are_most_significant_first_and_cross_words():
    s = S.Slot(bytes(S.DATA_SIZE))
    s.set_bits(0, 1, 1)
    assert s.word(0) == 0x80000000
    s.set_bits(28, 8, 0xa5)   # four bits in each of two words
    assert s.word(0) == 0x8000000a and s.word(4) == 0x50000000
    assert s.bits(28, 8) == 0xa5 and s.bits(0, 1) == 1
    with pytest.raises(S.SaveError):
        s.set_bits(5, 3, 8)


def test_store_writes_both_copies_with_their_digest():
    save = blank_save()
    save.slots[0].set_word(S.MUNNY, 1234)
    save.store(0)
    again = S.Save(bytes(save.raw))
    assert again.copy_ok(0, 0) and again.copy_ok(0, 1) and again.slots[1] is None
    off = S.AREA + S.BLOCK
    assert struct.unpack_from("<I", save.raw, off)[0] == S.MAGIC
    assert bytes(save.raw[off + 4:off + 24]) == hashlib.sha1(save.raw[off + 24:off + 24 + S.DATA_SIZE]).digest()
    assert again.slots[0].word(S.MUNNY) == 1234


def test_the_second_copy_serves_when_the_first_is_damaged():
    save = blank_save()
    save.raw[S.AREA + 0x100] ^= 1
    again = S.Save(bytes(save.raw))
    assert not again.copy_ok(0, 0) and again.slots[0] is not None


def test_text_round_trip_and_limits():
    packed = S.pack_text("Sora \u2605", 10)
    assert len(packed) == 15 and S.unpack_text(packed) == "Sora \u2605"
    assert packed[:3] == bytes((ord("S"), ord("o"), 0x11))   # page 0x00 is number 1
    with pytest.raises(S.SaveError):
        S.pack_text("eleven chars", 10)
    with pytest.raises(S.SaveError):
        S.pack_text("\u4e00", 10)


def test_floor_numbers_skip_every_tenth():
    assert [S.floor_of_letter(i) for i in (0, 8, 9, 17, 18, 89)] == [1, 9, 11, 19, 21, 99]
    s = blank_save().slots[0]
    for letters, floors in ((0, 0), (1, 1), (8, 8), (9, 10), (10, 11), (18, 20), (90, 100)):
        s.set_avatar_floors(letters)
        assert s.floor_count() == floors


def test_avatar_floors_codes_challenges_and_progress():
    s = blank_save().slots[0]
    s.set_avatar_floors(90, [5, 0], [31, 7, 1], ["Ann", "Bob"])
    r = s.record(10)
    assert (r["name"], r["code"], r["challenge"], r["seen"]) == ("Ann 12", 5, 7, 0)
    assert s.record(89)["name"] == "Bob 99" and r["met"] == 11 | 1 << 7 | 11 << 11
    s.set_avatar_reached(25)
    assert s.bits(*S.BIT_FLOOR_REACHED) == 25 and s.state("title") == 2 and s.state("bosses_cleared") == 3
    assert s.record(22)["cleared"] == 1 and s.record(23)["cleared"] == 0   # floors 25 and 26
    s.set_avatar_floors(9)
    assert s.bits(*S.BIT_FLOOR_REACHED) == 10
    with pytest.raises(S.SaveError):
        s.set_avatar_reached(11)
    with pytest.raises(S.SaveError):
        s.set_avatar_floors(1, [6])


def test_level_installs_and_removes_chips_only_in_free_cells():
    s = blank_save().slots[0]
    s.data[S.CELLS + S.CELL_COUNT - 1] = 2     # another chip stays
    s.set_level(12)
    assert s.level() == 12 and s.cells()[-1] == 2 and s.data[S.ITEM_COUNTS + S.ITEM_LEVEL_UP] == 11
    s.set_level(1)
    assert s.level() == 1 and s.cells()[-1] == 2


def test_command_line_never_touches_its_input(tmp_path, capsys):
    a, b = tmp_path / "a.sav", tmp_path / "b.sav"
    a.write_bytes(blank_save().raw)
    before = a.read_bytes()
    assert S.main(["edit", str(a), str(b), "--munny", "500", "--avatar-letters", "9", "--avatar-reached", "9",
                   "--room", "300", "--bits", "0xbea=1"]) == 0
    assert a.read_bytes() == before
    s = S.Save(b.read_bytes()).slots[0]
    assert s.word(S.MUNNY) == 500 and s.bits(*s.progress(S.BIT_ROOM)) == 300 and s.bits(S.BIT_CLEARED, 1) == 1
    assert S.main(["edit", str(a), str(a), "--force", "--munny", "1"]) == 2     # not onto itself
    assert S.main(["edit", str(a), str(b), "--munny", "1"]) == 2                # nor over another without --force
    assert S.main(["edit", str(a), str(b), "--force", "--munny", "-1"]) == 2
    assert S.main(["verify", str(b)]) == 0 and S.main(["show", str(b), "--floors"]) == 0
    assert "floor  9" in capsys.readouterr().out
