from tools.gen.hwaddr import Use, defines, region, scan


def test_io_cast():
    assert scan("void f(u16 x) {\n    *(volatile u16 *)0x04000304 = x;\n}\n") == [
        Use(0x04000304, "io", 2)]


def test_define_with_cast_is_shared():
    text = "#define LID ((*(volatile u16 *)0x02ffffa8 & 0x8000) >> 15)\n"
    assert scan(text) == [Use(0x02ffffa8, "shared", 1)]


def test_plain_integer_ignored():
    assert scan("x = 0x04000000;\n") == []


def test_pointer_cast_shared():
    assert scan("p = (u32 *)0x02fffff0;\n") == [Use(0x02fffff0, "shared", 1)]


def test_comments_ignored():
    text = ("/* *(vu16 *)0x04000000 = 1; */\n"
            "// *(vu16 *)0x04000004 = 1;\n"
            "s = \"(u8 *)0x05000000\";\n"
            "*(vu16 *)0x04000208 = 0; /* (u8 *)0x06000000 */\n")
    assert scan(text) == [Use(0x04000208, "io", 4)]


def test_literal_define_counts_only_when_cast():
    text = ("#define REG_IME 0x04000208\n"
            "#define FLAG 0x04000000\n"
            "*(vu16 *)REG_IME = 1;\n"
            "x = FLAG;\n")
    assert scan(text) == [Use(0x04000208, "io", 3)]


def test_header_macros():
    literal, pointer = defines("#define BASE (0x06000000)\n#define REG_DIVCNT (*(vu16 *)0x04000280)\n")
    assert literal == {"BASE": 0x06000000} and pointer == {"REG_DIVCNT": 0x04000280}
    text = "REG_DIVCNT = 0;\np = (u8 *)BASE;\nREG_DIVCNTX = 1;\n"
    assert scan(text, literal, pointer) == [Use(0x04000280, "io", 1), Use(0x06000000, "vram", 2)]


def test_cast_with_offset_expression():
    assert scan("p = (vu16 *)(0x04001000 + 8);\n") == [Use(0x04001000, "io", 1)]


def test_regions():
    assert region(0x01ff8000) == "itcm"
    assert region(0x027e0100) == "dtcm"
    assert region(0x027ffc00) == "shared"
    assert region(0x020a0000) == "mainram"
    assert region(0x05000400) == "palette"
    assert region(0x07000000) == "oam"
    assert region(0x00000010) is None
