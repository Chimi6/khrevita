from tools.gen import cmake, patches
from tools.gen.units import UnitList

PATCH = """# why
--- a/src/arm9/b.c
+++ b/src/arm9/b.c
@@ -1,1 +1,1 @@
-x
+y
"""


def unit_list():
    return UnitList({"arm9": ["src/arm9/a.c", "src/arm9/b.c", "src/arm9/c.c"],
                     "ov022": ["src/ov022/m.cpp"]})


def test_plan_sorts_units_into_flags_patches_and_skips():
    p = patches.parse(PATCH, "port/patches/arm9/b.patch")
    survey = {"src/arm9/a.c": "type-conflict", "src/arm9/b.c": "codewarrior-syntax"}
    plan = cmake.plan(unit_list(), survey, {"src/arm9/b.c": p})
    assert plan.sources == ["src/arm9/a.c", "src/arm9/b.c", "src/arm9/c.c"]
    assert plan.permissive == ["src/arm9/a.c"]
    assert list(plan.patched) == ["src/arm9/b.c"]
    assert list(plan.skipped) == ["src/ov022/m.cpp"]
    assert plan.missing_patches == []


def test_codewarrior_unit_without_patch_is_reported():
    plan = cmake.plan(unit_list(), {"src/arm9/b.c": "codewarrior-syntax"}, {})
    assert plan.missing_patches == ["src/arm9/b.c"]


def test_cxx_units_compiled_when_asked():
    plan = cmake.plan(unit_list(), {}, {}, cxx=True)
    assert "src/ov022/m.cpp" in plan.sources and not plan.skipped


def test_render_uses_patched_copy_and_flags(tmp_path):
    p = patches.parse(PATCH, str(tmp_path / "port/patches/arm9/b.patch"))
    plan = cmake.plan(unit_list(), {"src/arm9/a.c": "type-conflict"}, {"src/arm9/b.c": p})
    text = cmake.render(plan, tmp_path)
    assert '"${KHR_PATCHED}/src/arm9/b.c"' in text
    assert '"${KHR_DECOMP}/src/arm9/c.c"' in text
    assert "-Wno-error=int-conversion" in text
    assert "port/patches/arm9/b.patch" in text
    assert "src/ov022/m.cpp" in text.split("set(KHR_SKIPPED_UNITS")[1]


def test_write_keeps_unchanged_file(tmp_path):
    path = cmake.write("x\n", tmp_path)
    mtime = path.stat().st_mtime_ns
    cmake.write("x\n", tmp_path)
    assert path.stat().st_mtime_ns == mtime


def test_redirected_units_chain_after_patches(tmp_path):
    p = patches.parse(PATCH, str(tmp_path / "port/patches/arm9/b.patch"))
    plan = cmake.plan(unit_list(), {}, {"src/arm9/b.c": p},
                      redirected={"src/arm9/b.c", "src/arm9/c.c"})
    text = cmake.render(plan, tmp_path)
    sources = text.split("set(KHR_GAME_SOURCES")[1].split(")")[0]
    assert '"${KHR_REDIRECT}/src/arm9/b.c"' in sources
    assert '"${KHR_REDIRECT}/src/arm9/c.c"' in sources
    # the patch writes the patched copy; the redirect reads it
    assert 'add_custom_command(OUTPUT "${KHR_PATCHED}/src/arm9/b.c"' in text
    assert '"${KHR_PATCHED}/src/arm9/b.c" "${KHR_REDIRECT}/src/arm9/b.c"' in text
    assert '"${KHR_DECOMP}/src/arm9/c.c" "${KHR_REDIRECT}/src/arm9/c.c"' in text
