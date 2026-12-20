import json
import shutil

import pytest

from tools.gen import survey
from tools.gen.inventory import load
from tools.gen.units import UnitList

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs the build container")


@pytest.mark.parametrize("source, category", [
    ("src/survey/ok.c", "ok"),
    ("src/survey/missing_header.c", "missing-header"),
    ("src/survey/layout_check.c", "layout-check"),
    ("src/survey/codewarrior.c", "codewarrior-syntax"),
])
def test_compile_unit(decomp_tree, tmp_path, source, category):
    result = survey.compile_unit(decomp_tree, source, tmp_path / "obj")
    assert isinstance(result, survey.Result)
    assert result.source == source
    assert result.category == category
    assert result.ok == (category == "ok")
    if category != "ok":
        assert "error" in result.message


def test_missing_source_is_a_result(decomp_tree, tmp_path):
    result = survey.compile_unit(decomp_tree, "src/survey/absent.c", tmp_path)
    assert not result.ok and result.category == "other"


def test_run_writes_report(decomp_tree, tmp_path):
    inv = load(decomp_tree)
    units = UnitList({"arm9": ["src/survey/ok.c", "src/survey/missing_header.c"]}, [], inv.commit)
    results = survey.run(decomp_tree, units, tmp_path / "gen", jobs=2)
    assert [r.category for r in results] == ["missing-header", "ok"]
    data = json.loads((tmp_path / "gen" / "compile_survey.json").read_text())
    assert data["commit"] == inv.commit
    assert data["counts"] == {"missing-header": 1, "ok": 1}
    assert data["results"][1]["module"] == "arm9"


@pytest.mark.parametrize("stderr, category", [
    ("a.c:3:5: error: lvalue required as increment operand\n", "codewarrior-syntax"),
    ("a.c:3:5: error: static declaration of 'f' follows non-static declaration\n",
     "codewarrior-syntax"),
    ("a.c:3:5: error: assignment to 'int *' from 'int' makes pointer from integer without a "
     "cast [-Wint-conversion]\n", "type-conflict"),
    ("a.c:3:5: error: conflicting types for 'f'\n", "type-conflict"),
    ("a.c:2:9: error: expected '(' before '{' token\n    2 |     asm { nop }\n      |  ^\n",
     "codewarrior-syntax"),
    ("a.c:1:10: fatal error: x.h: No such file or directory\n", "missing-header"),
    ("gcc: fatal error: cannot execute 'cc1plus': posix_spawnp: No such file or directory\n",
     "other"),
])
def test_classify(stderr, category):
    assert survey.classify(stderr)[0] == category
