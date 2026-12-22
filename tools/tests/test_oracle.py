"""tools/dsfollow.py: the parts that need neither the emulator nor the game."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import dsfollow  # noqa: E402


def test_script(tmp_path):
    (tmp_path / "leg.txt").write_text("10-20 UP # north\n")
    (tmp_path / "s.txt").write_text("# a comment\n100-105 A\n200-300/40*4 A+B\n400-410 TOUCH@10,20>20,40\ninclude leg.txt 500\n")
    s = dsfollow.Script(tmp_path / "s.txt")
    assert s.at(99) == ("-", None) and s.at(105) == ("A", None)
    assert s.at(243) == ("A+B", None) and s.at(244) == ("-", None)
    assert s.at(405) == ("-", (15, 30))
    assert s.at(510) == ("UP", None) and s.at(521) == ("-", None)


def test_warps():
    env = {"KHR_TRACE_PLAYER": "10", "KHR_TELEPORT": "100:1,2,3+200-260/30:enemy"}
    assert dsfollow.warps_of(env) == [(100, 100, 1, 10), (200, 260, 30, 10)]


def test_trace(tmp_path):
    lines = ["1 0 1" + " -" * 13 + " 00000000000000ff - 1 5", "2 2 0 0 20064 0 0 ffffffff 0 0 1 2 3 4 5 6 ff 3e 2 5"]
    (tmp_path / "sync.txt").write_text("\n".join(lines) + "\n")
    t = dsfollow.read_trace(tmp_path / "sync.txt")
    assert t[1].pos is None and t[2].pos == (-1, 0, 0) and t[2].hp == 0x3E and t[2].ticks == 2 and t[2].seed32 == 5
    assert dsfollow.place(t[1]) == (0, None, None, 0) and dsfollow.place(t[2]) == (2, 0, 0x20064, 2)
