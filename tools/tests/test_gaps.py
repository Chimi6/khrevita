import json

from tools.gen import gaps
from tools.gen.inventory import load

from .conftest import git, run_cli


def by_module(report):
    result = {}
    for g in report.gaps:
        result.setdefault(g.module, []).append((g.kind, g.start, g.end))
    return result


def test_fixture_gaps(decomp_tree):
    report = gaps.compute(load(decomp_tree))
    assert by_module(report) == {
        "arm9": [("asm", 0x02000040, 0x02000080), ("unidentified", 0x02000080, 0x02000100)],
        "ov000": [("unidentified", 0x02100020, 0x02100040)],
        "ov001": [("unmatched", 0x02100000, 0x02100030), ("unidentified", 0x02100030, 0x02100040)],
    }
    asm = [g for g in report.gaps if g.kind == "asm"][0]
    assert asm.functions == ["func_02000040"]


def test_c_bytes(decomp_tree):
    report = gaps.compute(load(decomp_tree))
    assert report.c_bytes == 0x40 + 0x20
    assert report.asm_bytes == 0x40


def test_adjacent_gaps_merge(decomp_tree):
    sym = decomp_tree / "config/bk9e/arm9/symbols.txt"
    sym.write_text(sym.read_text() + "func_02000080 kind:function(arm,size=0x10) addr:0x02000080\n"
                   "func_02000090 kind:function(arm,size=0x10) addr:0x02000090\n")
    report = gaps.compute(load(decomp_tree))
    unmatched = [g for g in report.gaps if g.kind == "unmatched" and g.module == "arm9"]
    assert [(g.start, g.end, g.functions) for g in unmatched] == [
        (0x02000080, 0x020000a0, ["func_02000080", "func_02000090"])]


def test_report_json(decomp_tree, tmp_path):
    out = tmp_path / "gen"
    assert run_cli("--decomp", decomp_tree, "--build", out, "gaps").returncode == 0
    data = json.loads((out / "gaps.json").read_text())
    assert data["commit"] == load(decomp_tree).commit
    assert data["gaps"][0]["start"] == "0x02000040"


def test_stale_report_refused(decomp_tree, tmp_path):
    out = tmp_path / "gen"
    assert run_cli("--decomp", decomp_tree, "--build", out, "gaps").returncode == 0
    old = load(decomp_tree).commit
    ok = run_cli("--decomp", decomp_tree, "--build", out, "summary")
    assert ok.returncode == 0 and "unidentified" in ok.stdout
    git(decomp_tree, "commit", "-q", "--allow-empty", "-m", "newer")
    new = load(decomp_tree).commit
    result = run_cli("--decomp", decomp_tree, "--build", out, "summary")
    assert result.returncode == 1
    assert f"report is for decomp {old}, current is {new}: rerun gaps" in result.stderr
