// Tests of period16: the decompiler's type names in the period's spelling, in text and in a header.
#include "decompile/period16.hpp"

#include "core/testing.hpp"

namespace {

using namespace cb;
namespace p16 = cb::decompile::period16;

bool p16_has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

CB_TEST("decompile.period16.text", [] {
    CB_CHECK_EQ(p16::text("int2 __stdcall16far F(a1)\nint2 a1;\n{\n  uint4 x = (uint4)(xunknown2)a1;\n  uint1 *p;\n}\n"),
                std::string("int __stdcall16far F(a1)\nint a1;\n{\n  DWORD x = (DWORD)(WORD)a1;\n  BYTE *p;\n}\n"));
    // whole identifiers only, and not inside a literal
    CB_CHECK_EQ(p16::text("aint2 int2x uint1_ \"int2\" int4"), std::string("aint2 int2x uint1_ \"int2\" LONG"));
});

CB_TEST("decompile.period16.word_joins", [] {
    // CONCAT22(hi, lo) is MAKELONG(lo, hi); nested, and with calls and casts in the arguments
    CB_CHECK_EQ(p16::text("x = CONCAT22(a3,a4);"), std::string("x = MAKELONG(a4,a3);"));
    // a near pointer made of two words is far; one that says what it is stays
    CB_CHECK_EQ(p16::text("p = (s_X **)CONCAT22(ss(),&v);"), std::string("p = (s_X * __far *)MAKELONG(&v,ss());"));
    CB_CHECK_EQ(p16::text("p = *(int2 *)CONCAT22(a,b);"), std::string("p = *(int __far *)MAKELONG(b,a);"));
    CB_CHECK_EQ(p16::text("p = (uint2 __near32 *)CONCAT22(a,b);"), std::string("p = (WORD __near32 *)MAKELONG(b,a);"));
    CB_CHECK_EQ(p16::text("p = (int4)CONCAT22(a,b);"), std::string("p = (LONG)MAKELONG(b,a);"));
    CB_CHECK_EQ(p16::text("y = CONCAT22(f(a, b), CONCAT11(c, (uint1)d));"), std::string("y = MAKELONG(MAKEWORD((BYTE)d,c),f(a, b));"));
    CB_CHECK_EQ(p16::text("NOCONCAT22(a,b)"), std::string("NOCONCAT22(a,b)"));
});

CB_TEST("decompile.period16.header", [] {
    const std::string h = p16::header("typedef long long int8; typedef short int2; typedef unsigned char uint1;\n"
                                      "typedef int2 __cdecl code();\nextern uint4 __far __stdcall KERNEL_18();\n");
    CB_CHECK(p16_has(h, "typedef unsigned short WORD;"));
    CB_CHECK(p16_has(h, "typedef long long int8;"));            // (not one of the names it changes)
    CB_CHECK(!p16_has(h, "typedef short"));                     // the decompiler's own typedefs go
    CB_CHECK(!p16_has(h, "int2") && !p16_has(h, "uint1"));
    CB_CHECK(p16_has(h, "typedef int __cdecl code();"));
    CB_CHECK(p16_has(h, "extern DWORD __far __stdcall KERNEL_18();"));
});

}  // namespace
