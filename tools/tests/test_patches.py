import pytest

from tools.gen import patches

ORIGINAL = "int a;\nint b;\nint c;\nint d;\n"
PATCH = """# demo: why this patch exists
--- a/src/arm9/x.c
+++ b/src/arm9/x.c
@@ -2,2 +2,2 @@
 int b;
-int c;
+long c;
"""


def test_parse_reads_target_reason_and_hunks():
    p = patches.parse(PATCH)
    assert p.source == "src/arm9/x.c"
    assert p.why == "demo: why this patch exists"
    assert len(p.hunks) == 1 and p.hunks[0].old == ["int b;", "int c;"]


def test_apply_exact():
    assert patches.apply(ORIGINAL, patches.parse(PATCH)) == "int a;\nint b;\nlong c;\nint d;\n"


def test_apply_refuses_moved_code():
    with pytest.raises(patches.PatchError):
        patches.apply("int z;\n" + ORIGINAL, patches.parse(PATCH))


def test_two_hunks_track_line_shift():
    text = "".join(f"line{i}\n" for i in range(1, 11))
    p = patches.parse("""--- a/src/m/y.c
+++ b/src/m/y.c
@@ -2,1 +2,2 @@
-line2
+line2a
+line2b
@@ -8,1 +9,1 @@
-line8
+line8x
""")
    out = patches.apply(text, p).splitlines()
    assert out[1:3] == ["line2a", "line2b"] and out[8] == "line8x"


def test_target_must_be_under_src_or_eu():
    with pytest.raises(patches.PatchError):
        patches.parse(PATCH.replace("src/arm9/x.c", "../etc/x.c"))
    with pytest.raises(patches.PatchError):
        patches.parse(PATCH.replace("src/arm9/x.c", "tools/x.c"))
    # an EU gap fill source (port/gapfill.json) can be patched too
    assert patches.parse(PATCH.replace("src/arm9/x.c", "eu/src/x.c")).source == "eu/src/x.c"


def test_apply_file_writes_copy_and_leaves_source(tmp_path):
    (tmp_path / "d/src/arm9").mkdir(parents=True)
    src = tmp_path / "d/src/arm9/x.c"
    src.write_text(ORIGINAL)
    (tmp_path / "p.patch").write_text(PATCH)
    out = tmp_path / "out/src/arm9/x.c"
    patches.apply_file(tmp_path / "p.patch", tmp_path / "d", out)
    assert "long c;" in out.read_text() and src.read_text() == ORIGINAL


def test_repository_patches_apply_to_the_decomp():
    from tools.gen import decomp
    try:
        root = decomp.find()
    except decomp.ToolError:
        pytest.skip("decomp submodule not checked out")
    found = patches.load_dir(decomp.REPO_ROOT / "port" / "patches")
    assert found, "no patches found"
    for source, patch in found.items():
        patches.apply((root / source).read_text(encoding="utf-8"), patch)
