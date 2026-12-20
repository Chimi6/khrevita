import json

from tools.gen import units
from tools.gen.inventory import load


def add_matches(tree, *entries):
    path = tree / "matches.json"
    data = json.loads(path.read_text())
    data["matches"] += list(entries)
    path.write_text(json.dumps(data))


def entry(module, symbol, source):
    return {"module": module, "symbol": symbol, "language": "c", "source": source}


def test_fixture_list(decomp_tree):
    result = units.build_list(load(decomp_tree))
    assert result.sources == {
        "arm9": ["src/arm9/First_02000000.c", "src/arm9/data/Rodata_arm9_02000100.c"],
        "ov000": ["src/ov000/Second_02100000.c"],
    }
    assert result.problems == []


def test_each_source_once(decomp_tree):
    add_matches(decomp_tree, entry("arm9", "func_02000040", "src/arm9/First_02000000.c"))
    result = units.build_list(load(decomp_tree))
    assert result.sources["arm9"].count("src/arm9/First_02000000.c") == 1


def test_missing_source_reported(decomp_tree):
    add_matches(decomp_tree, entry("ov001", "func_ov001_02100000", "src/ov001/Gone_02100000.c"))
    result = units.build_list(load(decomp_tree))
    assert any("src/ov001/Gone_02100000.c" in p for p in result.problems)


def test_two_modules_and_outside_src_reported(decomp_tree):
    (decomp_tree / "lib").mkdir()
    (decomp_tree / "lib/x.c").write_text("int x;\n")
    add_matches(decomp_tree, entry("ov001", "func_ov001_02100000", "src/ov000/Second_02100000.c"),
                entry("arm9", "func_02000040", "lib/x.c"))
    problems = units.build_list(load(decomp_tree)).problems
    assert any("src/ov000/Second_02100000.c" in p and "ov000" in p and "ov001" in p
               for p in problems)
    assert any("lib/x.c" in p and "outside src/" in p for p in problems)


def test_asm_units_excluded(decomp_tree):
    result = units.build_list(load(decomp_tree))
    every = [s for paths in result.sources.values() for s in paths]
    assert "src/arm9/asm/Third_02000040.c" not in every
