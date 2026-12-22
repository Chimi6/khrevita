import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sansweep  # noqa: E402


def test_definition_line_with_function_pointer_types():
    assert sansweep.split_definition("void (*T) (void) make (int a, u32 (*f) (int))") == \
        ("void (*T) (void)", "make", "int a, u32 (*f) (int)")
    assert sansweep.split_definition("BOOL f (void)") == ("BOOL", "f", "void")


def test_arguments_split_at_the_top_level():
    assert sansweep.split_args('p->x, f (a, b), "a,b", 1') == ["p.x", "f (a, b)", '"a,b"', "1"]


def test_reports_are_attributed_to_the_game_function_above_the_copy():
    log = """==1==ERROR: AddressSanitizer: stack-buffer-overflow on address 0x40000000 at pc 0x1 bp 0x2 sp 0x3
READ of size 4 at 0x40000000 thread T0
    #0 0x1 in MIi_CpuCopy32 /x/port/hal/mi_copy.c:10
    #1 0x2 in Game_02001234 /x/external/kh-recoded-decomp/src/arm9/a/Game_02001234.c:7

SUMMARY: AddressSanitizer: stack-buffer-overflow
/x/external/kh-recoded-decomp/src/ov001/b.c:5:3: runtime error: index 8 out of bounds for type 'int [8]'
    #0 0x3 in B /x/external/kh-recoded-decomp/src/ov001/b.c:5
"""
    a, b = sansweep.parse_log(log)
    assert a[:4] == ("asan", "stack-buffer-overflow", "Game_02001234", "src/arm9/a/Game_02001234.c:7")
    assert b[:4] == ("ubsan", "bounds", "B", "src/ov001/b.c:5")


def test_every_suppression_has_a_reason():
    rules = sansweep.load_suppressions()
    assert rules and all(reason for _, _, reason in rules)


def test_indirect_calls_are_told_by_the_code_before_the_return_address():
    assert sansweep.is_indirect_call(b"\x90\xff\xd0", 3)
    assert sansweep.is_indirect_call(b"\xff\x50\x10", 3)
    assert not sansweep.is_indirect_call(b"\xe8\x00\x00\x00\x00", 5)
