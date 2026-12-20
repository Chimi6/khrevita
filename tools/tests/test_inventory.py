from tools.gen.inventory import Function, load

from .conftest import run_cli


def test_modules_and_functions(decomp_tree):
    inv = load(decomp_tree)
    assert set(inv.modules) == {"arm9", "ov000", "ov001"}
    assert inv.modules["arm9"].functions["func_02000040"] == Function(
        "arm9", "func_02000040", 0x02000040, 0x40, "arm")
    assert "func_020000f0" not in inv.modules["arm9"].functions  # zero size skipped
    assert inv.modules["arm9"].code_ranges == [(0x02000000, 0x02000100)]


def test_shared_overlay_addresses_both_counted(decomp_tree):
    inv = load(decomp_tree)
    for module in ("ov000", "ov001"):
        addresses = [f.address for f in inv.modules[module].functions.values()]
        assert addresses == [0x02100000]


def test_units_by_kind(decomp_tree):
    inv = load(decomp_tree)
    counts = {k: sum(u.kind == k for u in inv.units) for k in ("c", "asm", "data")}
    assert counts == {"c": 2, "asm": 1, "data": 1}
    data = [u for u in inv.units if u.kind == "data"][0]
    assert data.symbol == ".rodata@0x02000100"


def test_commit_read(decomp_tree):
    assert len(load(decomp_tree).commit) == 40


def test_missing_decomp():
    result = run_cli("inventory", "--decomp", "/nonexistent")
    assert result.returncode == 1
    assert "decomp not found: run git submodule update --init" in result.stderr
    assert "Traceback" not in result.stderr
