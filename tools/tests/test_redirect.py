import json

from tools.gen import gapfill, redirect
from tools.gen.decomp import ToolError

import pytest


def test_cast_literal_goes_through_khr_hw():
    text, n = redirect.rewrite("*(vu16 *)0x04000304 = x;\n")
    assert text == "*(vu16 *)KHR_HW(0x04000304) = x;\n" and n == 1


def test_hooked_register_in_code_but_not_in_data_units():
    assert "KHR_HW_HOOK(0x040002a0)" in redirect.rewrite("y = *(vs64 *)0x040002a0;")[0]
    assert "KHR_HW(0x040002a0)" in redirect.rewrite("y = *(vs64 *)0x040002a0;", hooks=False)[0]


def test_literal_macro_after_cast_and_offset_inside_cast():
    text, _ = redirect.rewrite("#define BASE 0x05000000\np = (u16 *)BASE;\n"
                               "q = (u32 *)(i * 4 + 0x02fffdc4);\n")
    assert "(u16 *)KHR_HW(BASE)" in text
    assert "(i * 4 + ((char *)KHR_HW(0x02fffdc4)))" in text


def test_constant_offset_after_a_base_is_mapped_with_it():
    text, _ = redirect.rewrite("(*(REGType32v *)(0x04000000 + 0x440)) = m;\n"
                               "(*(REGType32v *)(0x04000000 + 0x10 * i)) = m;\n"
                               "(*(REGType32v *)(0x04000000 + 0x4a4 + i)) = m;\n")
    assert "(*(REGType32v *)(((char *)KHR_HW(0x04000000 + 0x440)))) = m;" in text
    assert "(((char *)KHR_HW(0x04000000)) + 0x10 * i)" in text
    assert "(((char *)KHR_HW(0x04000000 + 0x4a4)) + i)" in text
    text, _ = redirect.rewrite("x = *(vu32 *)0x04000000 + 0x10;\n")   # pointer arithmetic: as before
    assert "*(vu32 *)KHR_HW(0x04000000) + 0x10;" in text


def test_literal_macro_behind_an_integer_cast():
    text, _ = redirect.rewrite("#define TM 0x04000102\n"
                               "*((vu16 *)((u32)TM + id * 4)) = c;\n")
    assert "((vu16 *)((u32)KHR_HW(TM) + id * 4))" in text


def test_header_macro_values_and_expressions():
    text, _ = redirect.rewrite("p = (u8 *)HW_X;\n", {"HW_X": 0x06000000})
    assert "KHR_HW(HW_X)" in text
    assert redirect.expression_defines("#define B (HW_MAIN_MEM + 0x007ffc30)\n",
                                       {"HW_MAIN_MEM": 0x02000000}) == {"B": 0x027ffc30}


def test_bare_shared_and_dtcm_addresses_become_host_numbers():
    text, n = redirect.rewrite("u32 f(void) { return 0x2fffc40U; }\n#define LO 0x027e0280\n"
                               "#if X == 0x027ffc40\n#endif\n")
    assert "return KHR_HW_U(0x2fffc40);" in text
    assert "#define LO KHR_HW_U(0x027e0280)" in text
    assert "#if X == 0x027ffc40" in text and n == 2


def test_main_ram_comments_and_plain_numbers_untouched():
    src = "/* (u16 *)0x04000000 */ x = 0x04000000; p = (u8 *)0x02100000;\n"
    assert redirect.rewrite(src) == (src, 0)


def test_conditional_bases_inside_cast():
    text, _ = redirect.rewrite("p = (void *)((m ? (0x06000000 + o) : 0x06200000) + b);")
    assert "((char *)KHR_HW(0x06000000))" in text and "((char *)KHR_HW(0x06200000))" in text


def test_rewrite_file_adds_header_and_line(tmp_path):
    src = tmp_path / "a.c"
    src.write_text("\ufeffint x = *(int *)0x04000000;\n", encoding="utf-8")
    macros = tmp_path / "m.json"
    macros.write_text(json.dumps({}))
    out = tmp_path / "out" / "a.c"
    assert redirect.rewrite_file(src, out, macros, "orig/a.c") == 1
    lines = out.read_text().splitlines()
    assert lines[:2] == ['#include "khr_hw.h"', '#line 1 "orig/a.c"']
    assert lines[2] == "int x = *(int *)KHR_HW(0x04000000);"   # BOM dropped


def test_overlay_headers_only_where_needed(tmp_path):
    inc = tmp_path / "include" / "nitro"
    inc.mkdir(parents=True)
    (inc / "hw.h").write_text("#define REG_IME (*(vu16 *)0x04000208)\n")
    (inc / "types.h").write_text("typedef int s32;\n")
    out = tmp_path / "overlay"
    assert redirect.overlay_headers(tmp_path / "include", out, {}) == ["nitro/hw.h"]
    assert "KHR_HW(0x04000208)" in (out / "nitro/hw.h").read_text()
    assert not (out / "nitro/types.h").exists()


def test_gapfill_entries(tmp_path):
    (tmp_path / "eu").mkdir()
    (tmp_path / "eu" / "f.c").write_text("void F(void) {}\n")
    manifest = tmp_path / "gapfill.json"
    manifest.write_text(json.dumps([{"module": "arm9", "symbol": "func_02000000",
                                     "source": "eu/f.c", "source_symbol": "F",
                                     "bindings": {"G": "0x02000040"}}]))
    fills = gapfill.load(manifest, tmp_path)
    assert fills[0].bindings == {"G": 0x02000040} and fills[0].source == "eu/f.c"
    manifest.write_text(json.dumps([{"module": "arm9", "symbol": "x", "source": "../f.c",
                                     "source_symbol": "F"}]))
    with pytest.raises(ToolError):
        gapfill.load(manifest, tmp_path)


def test_leaf_unit_local_address():
    text, n = redirect.rewrite("u32 f(void) { u32 value0 = 0x4001000U; return *(u32 *)value0; }")
    assert "u32 value0 = KHR_HW_U(0x4001000);" in text and n == 1
    assert redirect.rewrite("x = y | 0x04000000;") == ("x = y | 0x04000000;", 0)


def test_main_ram_symbol_address_becomes_the_global():
    text, _ = redirect.rewrite("u32 f(void) { u32 v = 0x2056f64U; return v; }",
                               symbols={0x02056f64: "data_02056f64"})
    assert text.startswith('extern char khr_sym_data_02056f64[] __asm__("data_02056f64");')
    assert "u32 v = ((unsigned int)khr_sym_data_02056f64);" in text


def test_thumb_function_address_becomes_the_function():
    text, _ = redirect.rewrite("void f(void) { g(0x20094e5); }", symbols={0x020094e5: "func_020094e4"})
    assert "g(((unsigned int)khr_sym_func_020094e4));" in text


def test_region_base_in_an_integer_addition():
    text, n = redirect.rewrite("void f(u32 o) { g(o + 0x5000000, 2); h(0x06200000 + o); }")
    assert "g(o + KHR_HW_U(0x5000000), 2);" in text and "h(KHR_HW_U(0x06200000) + o);" in text and n == 2
    assert redirect.rewrite("x = y & 0x06000000;") == ("x = y & 0x06000000;", 0)


def test_register_address_names_passed_to_calls():
    text, _ = redirect.rewrite("#define REG_BG2OFS_ADDR 0x04000018\n#define MASK 0x04000000\n"
                               "SetBgOffsetAt(REG_BG2OFS_ADDR, h, v);\nf(MASK, count);\n")
    assert "SetBgOffsetAt(KHR_HW_U(REG_BG2OFS_ADDR), h, v);" in text
    assert "f(MASK, count);" in text
    assert "#define REG_BG2OFS_ADDR 0x04000018\n" in text


def test_bitfield_run_followed_by_a_member_gets_a_zero_width_field():
    text = ("typedef struct { u32 a : 7;\n    u32 b : 1;\n    u8 pad[4];\n} S;\n"
            "struct T { u16 x : 3; u16 y : 13; };\n"
            "int f(int c) { return c ? g : 0; }\n")
    new, count = redirect.rewrite(text)
    assert "u32 b : 1; u32 : 0;\n    u8 pad[4];" in new
    assert "u16 y : 13; }" in new          # nothing follows the run
    assert "c ? g : 0; }" in new           # not a structure body
    assert count == 1


def test_table_words_in_data_units_stay_numbers():
    # a data unit's dumped table: words that only look like hardware addresses
    text, n = redirect.rewrite("void *const t[3] = {\n    (void *)0x07FE0804,\n    (void *)0x06060606,\n"
                               "    (void *)0x01010101,\n};\n", hooks=False)
    assert "KHR_HW" not in text and n == 0
    # function code keeps the rule
    text, _ = redirect.rewrite("void *t[1] = {(void *)0x05000200};\n")
    assert "KHR_HW(0x05000200)" in text


def test_register_looking_words_in_data_unit_tables():
    # a table of register addresses (the BG control registers) stays redirected
    text, _ = redirect.rewrite("const u32 t[4] = {\n    0x04000008, 0x0400000A, 0x0400000C, 0x0400000E,\n};\n",
                               hooks=False)
    assert text.count("KHR_HW_U(") == 4
    # a word among plain numbers is halfwords (NNS G2D's BG size table)
    text, n = redirect.rewrite("const u32 t[6] = {\n    0x00800080, 0x01000000, 0x00010100, 0x02000200,\n"
                               "    0x04000002, 0x00030400,\n};\n", hooks=False)
    assert "KHR_HW" not in text and n == 0
    # function code keeps the call-argument rule
    assert "KHR_HW_U(0x04000002)" in redirect.rewrite("f(0x04000002, 0x00800080);\n")[0]


def test_64bit_members_are_4_aligned():
    text = ("typedef unsigned long long u64;\ntypedef long long int s64;\n"
            "typedef struct { u32 a; long long t; unsigned long long u; double d; } S;\n"
            "long long f(long long a) { double z = a; return z; }\n")
    new, count = redirect.rewrite(text)
    assert "typedef unsigned long long u64 __attribute__((aligned(4)));" in new
    assert "typedef long long int s64 __attribute__((aligned(4)));" in new
    assert "{ u32 a; khr_s64_a4 t; khr_u64_a4 u; khr_f64_a4 d; } S;" in new
    assert "long long f(long long a) { double z = a; return z; }" in new   # not a struct body
    assert count == 5


def test_variadic_argument_lists_come_from_the_compiler():
    new, n = redirect.rewrite("void *f(char *d, const char *fmt, ...) {\n"
                     "    return g(d, fmt, (void *)(((unsigned int)&fmt & ~3u) + 4));\n}\n")
    assert n == 1 and "(void *)(KHR_VA_U(fmt))" in new
    new, n = redirect.rewrite("#define va_start(ap, last) ((ap) = (char *)(((int)&(last) & ~3) + 4))\n")
    assert n == 1 and "((ap) = (char *)(KHR_VA_U(last)))" in new
    new, n = redirect.rewrite("int f(void *menu, int mode, ...) { if (mode) mode &= 3; return g(menu, &mode, 1); }\n")
    assert n == 1 and "g(menu,(void *)(KHR_VA_U(mode) - 4), 1)" in new
    assert redirect.rewrite("int f(int mode) { return g(&mode); }\n")[1] == 0


def test_base_added_to_an_integer_variable():
    new, n = redirect.rewrite("#define HW_REG_BASE 0x04000000\nu32 f(int i) { u32 a = t[i]; a += HW_REG_BASE; "
                              "return *(u16 *)a; }\n")
    assert n == 1 and "a = KHR_HW_U(a + HW_REG_BASE);" in new
    assert redirect.rewrite("void f(void) { flags += 0x04000010; n += 3; }\n")[1] == 0


def test_narrow_results_are_widened_by_the_callee():
    new, n = redirect.rewrite("extern u16 f(int a);\nu16 f(int a)\n{\n    if (a) {\n        return 0xa000;\n    }\n"
                              "    return g(a, 1);\n}\n")
    assert new == ("extern int f(int a);\nint f(int a)\n{\n    if (a) {\n        return (u16)( 0xa000);\n    }\n"
                   "    return (u16)( g(a, 1));\n}\n")
    assert redirect.rewrite("int f(void) { return 1; }\nstatic u8 g(void) { return 1; }\nu16 *h(void) { return 0; }\n")[1] == 0


def test_named_register_plus_an_offset_as_an_argument():
    new, n = redirect.rewrite("#define REG_DISPCNT_ADDR 0x04000000\nvoid f(void) { g(REG_DISPCNT_ADDR + 0x50, 1, 0); "
                              "h(count + 1); }\n")
    assert n == 1 and "g(KHR_HW_U(REG_DISPCNT_ADDR + 0x50), 1, 0); h(count + 1);" in new
