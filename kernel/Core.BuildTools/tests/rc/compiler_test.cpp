// Resource scripts to .res files. The bytes are those Microsoft's RC (3.11 of Visual C++ 1.52c, and 2.0's) makes of the same scripts.
#include "build/rc/compiler.hpp"

#include "core/testing.hpp"

namespace rc = cb::build::rc;

namespace {

std::string hex(cb::ByteView b) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out;
    for (const std::uint8_t v : b) {
        out += kDigits[v >> 4];
        out += kDigits[v & 15];
    }
    return out;
}

rc::Compiled compiled(const std::string& script, bool is_32) {
    rc::Options options;
    options.is_32 = is_32;
    return rc::compile(script, "s.rc", options, [](const std::string&) { return std::optional<cb::Bytes>(); });
}

std::string in_16(const std::string& script) {
    const rc::Compiled c = compiled(script, false);
    return c.res ? hex(*c.res) : c.said.back();
}
// Without the empty resource at the beginning.
std::string in_32(const std::string& script) {
    const rc::Compiled c = compiled(script, true);
    return c.res ? hex(cb::ByteView(*c.res).subspan(32)) : c.said.back();
}

}  // namespace


CB_TEST("rc.data_and_kinds_of_ones_own", [] {
    CB_CHECK_EQ(in_16("1 RCDATA FIXED { 1, 2L \"a\" -3, 0x12345 }\n"
                          "7 MyKind { \"x\", \"y\\0\" }"),
                          "ff0a00ff010020000b00000001000200000061fdff45234d594b494e4400ff0700300003000000787900");
    CB_CHECK_EQ(in_32("1 RCDATA { 1, 2L \"a\" L\"b\\x263a\" }"),
                          "0b00000020000000ffff0a00ffff0100000000003000090400000000000000000100020000006162003a2600");
});

CB_TEST("rc.strings_in_blocks_of_sixteen", [] {
    CB_CHECK_EQ(in_16("STRINGTABLE { 17, \"b\" 1 \"a\\0c\" }\n"
                          "STRINGTABLE PRELOAD { 2, \"d\" }"),
                          "ff0600ff02003010110000000001620000000000000000000000000000ff0600ff0100301012000000000161016400000000000000000000000000");
    CB_CHECK_EQ(in_32("STRINGTABLE { 17, \"b\\200\" 1 \"a\\0c\\0\" }\n"
                          "LANGUAGE 7, 1\n"
                          "STRINGTABLE { 2, \"d\" }"),
                          "2400000020000000ffff0600ffff020000000000301009040000000000000000000002006200ac200000000000000000000000000000000000000000"
                          "00000000000000002600000020000000ffff0600ffff0100000000003010090400000000000000000000030061000000630000000000000000000000"
                          "00000000000000000000000000000000000000002200000020000000ffff0600ffff0100000000003010070400000000000000000000000001006400"
                          "00000000000000000000000000000000000000000000000000000000");
});

CB_TEST("rc.menus", [] {
    CB_CHECK_EQ(in_16("1 MENU { MENUITEM \"&A\", 1, GRAYED, HELP MENUITEM SEPARATOR POPUP \"P\", CHECKED { MENUITEM \"b\" 2 } }"),
                          "ff0400ff010030101a0000000000000001400100264100000000000098005000800002006200");
    CB_CHECK_EQ(in_32("1 MENU { MENUITEM \"&A\", 1, GRAYED, HELP MENUITEM SEPARATOR POPUP \"P\", CHECKED { MENUITEM \"b\" 2 } }"),
                          "2200000020000000ffff0400ffff01000000000030100904000000000000000000000000010001002600410000000000000000009800500000008000"
                          "0200620000000000");
    CB_CHECK_EQ(in_32("1 MENUEX 5 { MENUITEM \"a\", 1, 2, 3 POPUP \"p\", 4, 0, 0, 6 { MENUITEM \"bc\", 5 } }"),
                          "4800000020000000ffff0400ffff01000000000030100904000000000000000001000400050000000200000003000000010000000000610000000000"
                          "0000000000000000040000008100700000000000060000000000000000000000050000008000620063000000");
});

CB_TEST("rc.accelerators", [] {
    CB_CHECK_EQ(in_16("1 ACCELERATORS { \"^C\", 1 \"a\", 2, VIRTKEY, SHIFT 0x70, 3, VIRTKEY, ALT, NOINVERT \"ab\", 4 }"),
                          "ff0900ff01003000140000000003000100054100020013700003008062610400");
    CB_CHECK_EQ(in_32("1 ACCELERATORS { \"^C\", 1 \"a\", 2, VIRTKEY, SHIFT 0x70, 3, VIRTKEY, ALT, NOINVERT \"ab\", 4 }"),
                          "2000000020000000ffff0900ffff01000000000030000904000000000000000000000300010000000500410002000000130070000300000080006261"
                          "04000000");
});

CB_TEST("rc.a_dialog_with_the_short_statements", [] {
    CB_CHECK_EQ(in_16("x DIALOG 1, 2, 30, 40\n"
                          "CAPTION \"T\"\n"
                          "FONT 8, \"Helv\"\n"
                          "MENU m\n"
                          "{ LTEXT \"a\", -1, 1, 2, 3, 4\n"
                          "DEFPUSHBUTTON \"b\", 2, 1, 2, 3, 4, NOT 0x10000 | 2\n"
                          "EDITTEXT 3, 1, 2, 3, 4\n"
                          "ICON 5, 4, 1, 2, 3, 4\n"
                          "CONTROL \"c\", 5, \"MyClass\", 0x20L, 1, 2, 3, 4 }"),
                          "ff0500580030107a0000004000c88005010002001e0028006d00005400080048656c76000100020003000400ffff0000025082610000010002000300"
                          "0400020003000050806200000100020003000400030000008150810000010002000300040004000300005082ff050000010002000300040005002000"
                          "00504d79436c61737300630000");
    CB_CHECK_EQ(in_32("x DIALOG 1, 2, 30, 40\n"
                          "CAPTION \"T\"\n"
                          "FONT 8, \"Helv\"\n"
                          "MENU m\n"
                          "EXSTYLE 9\n"
                          "{ LTEXT \"a\", -1, 1, 2, 3, 4\n"
                          "DEFPUSHBUTTON \"b\", 2, 1, 2, 3, 4, NOT 0x10000 | 2, 1\n"
                          "AUTOCHECKBOX \"e\", 3, 1, 2, 3, 4\n"
                          "ICON 5, 4, 1, 2, 3, 4\n"
                          "CONTROL \"c\", 5, BUTTON, 0x20L, 1, 2, 3, 4 }"),
                          "b400000020000000ffff050058000000000000003010090400000000000000004000c880090000000500010002001e0028006d000000000054000000"
                          "0800480065006c007600000000000250000000000100020003000400ffffffff8200610000000000030000500100000001000200030004000200ffff"
                          "8000620000000000030001500000000001000200030004000300ffff8000650000000000030000500000000001000200030004000400ffff8200ffff"
                          "05000000200000500000000001000200030004000500ffff8000630000000000");
    CB_CHECK_EQ(in_32("1 DIALOGEX 1, 2, 3, 4, 5\n"
                          "FONT 8, \"H\", 700, 1\n"
                          "{ PUSHBUTTON \"b\", 2, 5, 6, 7, 8, 1, 2, 3 LTEXT \"a\", 1, 5, 6, 7, 8 }"),
                          "7200000020000000ffff0500ffff0100000000003010090400000000000000000100ffff050000000000000040008880020001000200030004000000"
                          "000000000800bc020100480000000000030000000200000001000150050006000700080002000000ffff800062000000000000000000000000000000"
                          "00000250050006000700080001000000ffff82006100000000000000");
});

CB_TEST("rc.version_information", [] {
    CB_CHECK_EQ(in_16("1 VERSIONINFO\n"
                          "FILEVERSION 1, 2\n"
                          "PRODUCTVERSION 3,4,5,6\n"
                          "FILEOS 0x10001L\n"
                          "{ BLOCK \"StringFileInfo\" { BLOCK \"040904E4\" { VALUE \"Name\", \"ab\\0\" VALUE \"E\", \"c\", \"d\" } } BLOCK \"V\" { VALUE \"T\", 0x409, 1252 } }"),
                          "ff1000ff010030009c0000009c00340056535f56455253494f4e5f494e464f00bd04effe000001000200010000000000040003000600050000000000"
                          "0000000001000100000000000000000000000000000000003e000000537472696e6746696c65496e666f00002a000000303430393034453400000000"
                          "0f0003004e616d6500000000616200000a000200450000006364000014000000560000000c000400540000000904e404");
    CB_CHECK_EQ(in_32("1 VERSIONINFO\n"
                          "FILEVERSION 1, 2\n"
                          "PRODUCTVERSION 3,4,5,6\n"
                          "FILEOS 0x10001L\n"
                          "{ BLOCK \"StringFileInfo\" { BLOCK \"040904E4\" { VALUE \"Name\", \"ab\\0\" VALUE \"E\", \"\\0\" } } BLOCK \"V\" { VALUE \"T\", 0x409, 1252 } }"),
                          "d800000020000000ffff1000ffff010000000000300009040000000000000000d80034000000560053005f00560045005200530049004f004e005f00"
                          "49004e0046004f0000000000bd04effe0000010002000100000000000400030006000500000000000000000001000100000000000000000000000000"
                          "0000000060000000010053007400720069006e006700460069006c00650049006e0066006f0000003c00000001003000340030003900300034004500"
                          "340000001600040001004e0061006d006500000061006200000000000c00000001004500000000001c00000001005600000000001000040000005400"
                          "000000000904e404");
});

CB_TEST("rc.what_is_wrong_is_said_with_its_line_and_number", [] {
    CB_CHECK_EQ(in_16("\n1 RCDATA FOO"), "s.rc(2) : error RW2002: BEGIN expected in RCData");
    CB_CHECK_EQ(in_32("1 BITMAP no.bmp"), "s.rc (1) : error RC2135 : file not found: no.bmp");
    CB_CHECK_EQ(in_16("1 MENU { }"), "s.rc(1) : error RW2002: Empty menus not allowed");
    CB_CHECK_EQ(in_32("STRINGTABLE { 1, \"a\" 1, \"b\" }"), "s.rc (1) : error RC2151 : cannot reuse string constants");
    CB_CHECK_EQ(in_16("1 DIALOG 1, 2, 3, 4 { AUTOCHECKBOX \"a\", 1, 1, 2, 3, 4 }"), "s.rc(1) : error RW2001 : undefined keyword or key name: AUTOCHECKBOX");
    CB_CHECK_EQ(compiled("1 ACCELERATORS { \"a\", 1, SHIFT }", true).said.at(0), "s.rc (1) : warning RC4203: SHIFT or CONTROL used without VIRTKEY");
});
