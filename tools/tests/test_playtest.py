import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import playtest as P  # noqa: E402


def test_parse_shots_reads_directives_and_ignores_other_comments():
    text = "1700-1705 A   # title\n# shot 21800 First battle: command deck\n#shot 5 Early  \n# shotgun 3 x\n# note\n"
    assert P.parse_shots(text) == [(21800, "First battle: command deck"), (5, "Early")]


def test_all_checked_in_scripts_have_shots_within_limit():
    for name in P.CHAIN:
        shots = P.parse_shots((P.INPUT_DIR / (name + ".txt")).read_text())
        assert 5 <= len(shots) <= P.MAX_DUMPS
        assert len({f for f, _ in shots}) == len(shots)


def test_resolve_scripts_adds_save_sources_in_chain_order():
    assert P.resolve_scripts(["traverse"]) == ["awakening", "islands", "traverse"]
    assert P.resolve_scripts(["traverse2"]) == ["awakening", "islands", "traverse", "traverse2"]
    assert P.resolve_scripts(["field_walk"]) == ["field_walk"]


def make_ppm(w, h, fn):
    return b"P6\n%d %d\n255\n" % (w, h) + b"".join(bytes(fn(x, y)) for y in range(h) for x in range(w))


def test_ppm_to_png_round_trip():
    ppm = make_ppm(4, 3, lambda x, y: (x * 10, y * 20, 7))
    w, h, rgb = P.read_ppm(ppm)
    png = P.write_png(w, h, rgb)
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    assert P.read_png(png) == (4, 3, rgb)


def test_ppm_header_comment():
    w, h, rgb = P.read_ppm(b"P6\n# c\n1 1\n255\n\x01\x02\x03")
    assert (w, h, rgb) == (1, 1, b"\x01\x02\x03")


def test_count_diff_pixels():
    a = bytes([0, 0, 0] * 4)
    b = bytes([0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 9])
    assert P.count_diff_pixels(a, a) == 0
    assert P.count_diff_pixels(a, b) == 2
    assert P.count_diff_pixels(a, a[:6]) == -1


def test_mark_changes_and_gallery(tmp_path):
    prev, cur = tmp_path / "prev", tmp_path / "cur"
    prev.mkdir()
    cur.mkdir()
    same = P.write_png(2, 1, b"\1\1\1\2\2\2")
    for d in (prev, cur):
        (d / "s_1.png").write_bytes(same)
    (prev / "s_2.png").write_bytes(P.write_png(2, 1, b"\0" * 6))
    (cur / "s_2.png").write_bytes(P.write_png(2, 1, b"\0\0\0\5\5\5"))
    (cur / "s_3.png").write_bytes(same)
    old = [{"script": "s", "frame": 1, "label": "a", "png": "s_1.png"},
           {"script": "s", "frame": 2, "label": "b", "png": "s_2.png"}]
    (prev / "manifest.json").write_text(json.dumps({"meta": {}, "shots": old}))
    shots = [{"script": "s", "frame": 1, "label": "a", "png": "s_1.png"},
             {"script": "s", "frame": 2, "label": "b", "png": "s_2.png"},
             {"script": "s", "frame": 3, "label": "new", "png": "s_3.png"},
             {"script": "s", "frame": 4, "label": "gone", "png": None}]
    P.mark_changes(shots, prev, cur)
    assert [s["changed"] for s in shots] == [0, 1, None, None]
    page = P.render_gallery(P.build_manifest(shots, {"title": "t </script>", "run": "r", "previous": "prev"}))
    assert "s_2.png" in page and '"changed": 1' in page
    assert "</script>" not in page.split("const M=")[1].split(";\nconst shots")[0]
    assert "http://" not in page and "https://" not in page


def test_previous_run_picks_latest_other_run(tmp_path):
    for n in ("2026-01-01_0000", "2026-01-02_0000", "2026-01-03_0000"):
        (tmp_path / n).mkdir()
        (tmp_path / n / "manifest.json").write_text("{}")
    assert P.previous_run(tmp_path, tmp_path / "2026-01-03_0000").name == "2026-01-02_0000"


def test_summarize_checks():
    log = ("x\nkhrevita: 3D check frame 1: 0 of 49152 pixels differ, 0 by more than 4 steps\n"
           "khrevita: 3D check frame 2: 30 of 49152 pixels differ, 7 by more than 4 steps\n")
    assert P.summarize_checks(log) == {"frames": 2, "with_diff": 1, "worst_differ": 30, "worst_big": 7}
    assert P.summarize_checks("nothing") == {}


def test_embed_images_makes_a_self_contained_page(tmp_path):
    png = P.write_png(2, 1, b"\1\1\1\2\2\2")
    (tmp_path / "s_1.png").write_bytes(png)
    (tmp_path / "s_1a.png").write_bytes(png)
    shots = [{"script": "s", "frame": 1, "label": "a", "png": "s_1.png", "png_a": "s_1a.png"},
             {"script": "s", "frame": 2, "label": "gone", "png": None}]
    m = P.build_manifest(shots, {"title": "t", "run": "r"})
    e = P.embed_images(m, tmp_path)
    assert m["shots"][0]["png"] == "s_1.png"  # the original is left as it was
    assert e["shots"][0]["png"].startswith("data:image/png;base64,")
    assert e["shots"][0]["png_a"].startswith("data:image/png;base64,")
    assert e["shots"][1]["png"] is None
    page = P.render_gallery(e)
    assert "s_1.png" not in page and "data:image/png;base64," in page


def test_script_env_reads_directives_and_includes(tmp_path):
    (tmp_path / "a.txt").write_text("# env KHR_CHEAT=god\n10 A\n# environment KHR_NO=1\n")
    (tmp_path / "b.txt").write_text("include a.txt\n# env KHR_CHEAT=god,strong KHR_X=1\n# env nothing\n")
    assert P.khrun.script_env(tmp_path / "a.txt") == {"KHR_CHEAT": "god"}
    assert P.khrun.script_env(tmp_path / "b.txt") == {"KHR_CHEAT": "god,strong", "KHR_X": "1"}
    (tmp_path / "c.txt").write_text("# env KHR_TELEPORT=1:0,0,0\n# env KHR_TELEPORT=2:enemy\n")
    (tmp_path / "d.txt").write_text("include c.txt\n# env KHR_TELEPORT=3:1,1,1\n")
    assert P.khrun.script_env(tmp_path / "d.txt") == {"KHR_TELEPORT": "1:0,0,0+2:enemy+3:1,1,1"}


def test_savedit_directive_changes_the_copy_only(tmp_path):
    from tools.tests.test_savedit import S, blank_save
    src, dst, script = tmp_path / "in.sav", tmp_path / "out.sav", tmp_path / "s.txt"
    src.write_bytes(blank_save().raw)
    before = src.read_bytes()
    script.write_text("# a floor\n# savedit --avatar-letters 9 --avatar-reached 8\n10 A\n")
    P.khrun.prepare_save(script, src, dst)
    slot = S.Save(dst.read_bytes()).slots[0]
    assert slot.floor_count() == 10 and slot.bits(*S.BIT_FLOOR_REACHED) == 8 and src.read_bytes() == before
    script.write_text("10 A\n")
    P.khrun.prepare_save(script, src, dst)
    assert dst.read_bytes() == before


def test_first_parting_names_the_frame_and_the_fields(tmp_path):
    line = "%d 2 0 1 5 0 0 1 2 3 4 5 6 7 8 9 00000000%08x 64 %x 77\n"
    a, b = tmp_path / "a", tmp_path / "b"
    a.write_text("".join(line % (f, f, f) for f in range(1, 6)))
    b.write_text("".join(line % (f, f + (f >= 4), f) for f in range(1, 6)))
    assert P.first_parting(a, a) is None
    assert P.first_parting(a, b) == (4, ["random seed"])
    b.write_text("".join(line % (f, f, f) for f in range(1, 4)))
    assert P.first_parting(a, b) == (4, ["end of the run"])


def test_arm_binaries_run_under_qemu(tmp_path):
    arm, x86 = tmp_path / "arm", tmp_path / "x86"
    arm.write_bytes(b"\x7fELF" + b"\0" * 14 + b"\x28\0")
    x86.write_bytes(b"\x7fELF" + b"\0" * 14 + b"\x03\0")
    cmd = P.game_command(arm, {"KHR_HEADLESS": "1"}, "rom.nds")
    assert "qemu-arm" in cmd and cmd[cmd.index("env") + 1] == "KHR_HEADLESS=1" and cmd[-2:] == [str(arm), "rom.nds"]
    assert "qemu-arm" not in P.game_command(x86, {}, "rom.nds")
