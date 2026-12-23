#include "toolchain/asm/asm_expr.hpp"

#include <string>

#include "core/error.hpp"
#include "core/testing.hpp"

// The one expression evaluator, once per Syntax: what each assembler's dialect reads and, as much, what it refuses (an expression one
// assembler rejected is still rejected by it, however another accepts it). The per-CPU table: work/asm-expr-29/syntax.md.

namespace ae = cb::decompile::asm_expr;

namespace {

const cb::decompile::NameLabels& names() {
    static const cb::decompile::NameLabels n = {{"X", 5}, {"loop", 0x1234}, {"big", 0x12348000}, {".dot", 7}, {"@at", 9}, {"$dol", 11}, {"$", 13}, {"a", 3}, {"b", 4}};
    return n;
}

std::int64_t ev(const ae::Syntax& s, const char* expr, std::uint32_t pc = 0, bool lenient = false) { return ae::eval(expr, names(), s, pc, lenient); }

bool refused(const ae::Syntax& s, const char* expr, std::uint32_t pc = 0, bool lenient = false) {
    try {
        (void)ae::eval(expr, names(), s, pc, lenient);
    } catch (const cb::ParseError&) {
        return true;
    }
    return false;
}

bool unknown_label(const ae::Syntax& s, const char* expr, bool lenient = false) {
    try {
        (void)ae::eval(expr, names(), s, 0, lenient);
    } catch (const ae::UnknownLabel&) {
        return true;
    } catch (const cb::ParseError&) {
        return false;
    }
    return false;
}

bool says(const ae::Syntax& s, const char* expr, const char* text) {
    try {
        (void)ae::eval(expr, names(), s, 0, false);
    } catch (const cb::ParseError& e) {
        return std::string(e.what()).find(text) != std::string::npos;
    }
    return false;
}

}  // namespace

CB_TEST("decompile.asm_expr.z80", [] {
    const ae::Syntax& s = ae::kZ80Syntax;
    CB_CHECK_EQ(ev(s, "$1F"), 31);
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "1Fh"), 31);
    CB_CHECK_EQ(ev(s, "%0101"), 5);
    CB_CHECK_EQ(ev(s, "'A'"), 65);
    CB_CHECK_EQ(ev(s, "$+2", 0x1000), 0x1002);
    CB_CHECK_EQ(ev(s, "<$1234"), 0x34);
    CB_CHECK_EQ(ev(s, ">$1234+$100"), 0x13);
    CB_CHECK_EQ(ev(s, "7/2"), 3);
    CB_CHECK_EQ(ev(s, "-7/2"), -4);   // floor division
    CB_CHECK_EQ(ev(s, "1<<2+1"), 8);
    CB_CHECK_EQ(ev(s, "1|2^3&4"), 3);
    CB_CHECK_EQ(ev(s, "~0"), -1);
    CB_CHECK_EQ(ev(s, "(1+2)*3"), 9);
    CB_CHECK_EQ(ev(s, ".dot+@at"), 16);
    CB_CHECK(unknown_label(s, "nope+1"));
    CB_CHECK(unknown_label(s, "1 + * nope"));   // (names are resolved as the text is split, before a syntax error)
    CB_CHECK(refused(s, "1/0"));
    CB_CHECK(refused(s, "1<<-1"));
    CB_CHECK(refused(s, "9223372036854775807+1"));
    CB_CHECK(refused(s, "99999999999999999999"));
    CB_CHECK(refused(s, "1 2"));
    CB_CHECK(refused(s, "1 < 2"));
    CB_CHECK(refused(s, "1+"));
    CB_CHECK(refused(s, "(1"));
    CB_CHECK(refused(s, ""));
    CB_CHECK(refused(s, "*3"));      // (`*` is only the Z80's multiplication)
    CB_CHECK(refused(s, ".", 5));    // (a name, and not here)
    CB_CHECK(says(s, "1/0", "division by zero in \"1/0\""));
    CB_CHECK(says(s, "1 #", "unexpected '#' in \"1 #\""));
    CB_CHECK(ae::try_eval("nope", names(), s).error().kind() == "UnknownLabel");
});

CB_TEST("decompile.asm_expr.m68k", [] {
    const ae::Syntax& s = ae::kM68kSyntax;
    CB_CHECK_EQ(ev(s, "*", 0x40), 0x40);   // `*` alone is here
    CB_CHECK_EQ(ev(s, " * ", 0x40), 0x40);
    CB_CHECK_EQ(ev(s, "$", 0x40), 0x40);
    CB_CHECK_EQ(ev(s, "2*3"), 6);
    CB_CHECK_EQ(ev(s, "$10+X"), 21);
    CB_CHECK(refused(s, "*+2", 0x40));     // (only the lone `*`)
    CB_CHECK(refused(s, "1/0"));
    CB_CHECK(unknown_label(s, "nope"));
    // and the Z80's, not m68k's, is the one that reads `*` alone as a missing operand
    CB_CHECK(refused(ae::kZ80Syntax, "*", 0x40));
});

CB_TEST("decompile.asm_expr.arm", [] {
    const ae::Syntax& s = ae::kArmSyntax;
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "0b101"), 5);
    CB_CHECK_EQ(ev(s, ".+4", 0x100), 0x104);
    CB_CHECK_EQ(ev(s, "."), 0);
    CB_CHECK_EQ(ev(s, "7/2"), 3);
    CB_CHECK_EQ(ev(s, "-7/2"), -3);   // truncating division
    CB_CHECK_EQ(ev(s, "3^5"), 6);
    CB_CHECK_EQ(ev(s, "1|2^3&4"), 3);
    CB_CHECK_EQ(ev(s, "1<<62"), 1ll << 62);
    CB_CHECK_EQ(ev(s, "$dol+.dot"), 18);   // `$` and `.` are name characters
    CB_CHECK_EQ(ev(s, "  ( 1 + 2 ) * 3 "), 9);
    CB_CHECK(refused(s, "1<<63"));         // (a shift count past 62)
    CB_CHECK(refused(s, "1>>-1"));
    CB_CHECK(refused(s, "1/0"));
    CB_CHECK(refused(s, "0b2"));
    CB_CHECK(refused(s, "0xFFFFFFFFFFFFFFFFF"));
    CB_CHECK(refused(s, "1Fh"));
    CB_CHECK(refused(s, "%101"));
    CB_CHECK(refused(s, "<5"));
    CB_CHECK(refused(s, "'a'"));
    CB_CHECK(refused(s, "1 2"));
    CB_CHECK(refused(s, "x@ha"));
    CB_CHECK(refused(s, ""));
    CB_CHECK(unknown_label(s, "nowhere"));
    CB_CHECK(unknown_label(s, "nowhere", true));   // (no lenient mode)
    CB_CHECK(says(s, "1/0", "1/0 (division by zero)"));
    CB_CHECK(says(s, "(1", "a ')' is missing"));
    CB_CHECK(says(s, "1 2", "unexpected '2'"));
});

CB_TEST("decompile.asm_expr.mips", [] {
    const ae::Syntax& s = ae::kMipsSyntax;
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "%hi(big)"), 0x1235);
    CB_CHECK_EQ(ev(s, "%lo(big)"), 0x8000);
    CB_CHECK_EQ(ev(s, "%hi(big)+1"), 0x1236);
    CB_CHECK_EQ(ev(s, ".+8", 0x20), 0x28);
    CB_CHECK_EQ(ev(s, "@at"), 9);         // `@` is a name character, `$` is not
    CB_CHECK_EQ(ev(s, ".dot"), 7);
    CB_CHECK_EQ(ev(s, "-7/2"), -3);
    CB_CHECK(refused(s, "0b1"));
    CB_CHECK(refused(s, "$dol"));
    CB_CHECK(refused(s, "%hi(big"));
    CB_CHECK(refused(s, "%hi big"));
    CB_CHECK(refused(s, "big@ha"));
    CB_CHECK(refused(s, "1<<63"));
    CB_CHECK(unknown_label(s, "nowhere"));
    CB_CHECK(says(s, "", "an operand is missing"));
});

CB_TEST("decompile.asm_expr.ppc", [] {
    const ae::Syntax& s = ae::kPpcSyntax;
    CB_CHECK_EQ(ev(s, "big@ha"), 0x1235);
    CB_CHECK_EQ(ev(s, "big@l"), 0x8000);
    CB_CHECK_EQ(ev(s, "big@h"), 0x1234);
    CB_CHECK_EQ(ev(s, "(big+1)@l"), 0x8001);
    CB_CHECK_EQ(ev(s, "big @ha"), 0x1235);
    CB_CHECK_EQ(ev(s, "$dol*2"), 22);     // `$` is a name character, `@` is not
    CB_CHECK_EQ(ev(s, ".-4", 0x10), 0xC);
    CB_CHECK_EQ(ev(s, "7/2"), 3);
    CB_CHECK(refused(s, "@at"));
    CB_CHECK(refused(s, "0b1"));
    CB_CHECK(refused(s, "%hi(big)"));
    CB_CHECK(refused(s, "big@x"));
    CB_CHECK(refused(s, "1<<63"));
    CB_CHECK(unknown_label(s, "nowhere"));
});

CB_TEST("decompile.asm_expr.a64", [] {
    const ae::Syntax& s = ae::kA64Syntax;
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "0b101"), 5);
    CB_CHECK_EQ(ev(s, ":lo12:0x12345"), 0x345);
    CB_CHECK_EQ(ev(s, ":lo12:big+1"), 0x1);      // (the operand of :lo12: is a unary term)
    CB_CHECK_EQ(ev(s, "1<<64"), 1);              // the shift count is taken modulo 64
    CB_CHECK_EQ(ev(s, "-8>>1"), -4);
    CB_CHECK_EQ(ev(s, "1|2&3"), 3);
    CB_CHECK_EQ(ev(s, "2+3*4"), 14);
    CB_CHECK_EQ(ev(s, "0xFFFFFFFFFFFFFFFFF"), -1);   // a number too big wraps
    CB_CHECK_EQ(ev(s, "0b101", 0, true), 5);
    CB_CHECK_EQ(ev(s, "nowhere+1", 0, true), 1);  // lenient: an unknown name is 0
    CB_CHECK_EQ(ev(s, "$dol"), 11);
    CB_CHECK(refused(s, "7/2"));                 // (no division, no ^, no here)
    CB_CHECK(refused(s, "1^2"));
    CB_CHECK(refused(s, "0b102"));
    CB_CHECK(refused(s, "0x"));
    CB_CHECK(refused(s, "@at"));
    CB_CHECK(refused(s, "1 2"));
    CB_CHECK(refused(s, ""));
    CB_CHECK(refused(s, "(1"));
    CB_CHECK(refused(s, "nowhere"));
    CB_CHECK(!unknown_label(s, "nowhere"));      // (a plain ParseError)
    CB_CHECK(refused(s, ".", 5));                // (a name)
    CB_CHECK(says(s, "7/2", "bad expression '7/2': unexpected '/2'"));
    CB_CHECK(says(s, "nowhere", "undefined symbol 'nowhere'"));
    CB_CHECK(says(s, "(1", "missing ')'"));
    CB_CHECK(says(s, "0x", "a number is missing its digits"));
});

CB_TEST("decompile.asm_expr.cp1610", [] {
    const ae::Syntax& s = ae::kCp1610Syntax;
    CB_CHECK_EQ(ev(s, "$1F"), 31);
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "10"), 10);
    CB_CHECK_EQ(ev(s, "X+2-1"), 6);
    CB_CHECK_EQ(ev(s, "- -3"), 3);
    CB_CHECK_EQ(ev(s, "-X"), -5);
    CB_CHECK_EQ(ev(s, "5-"), 5);                 // (a trailing sign is not refused)
    CB_CHECK_EQ(ev(s, ".dot"), 7);
    CB_CHECK(refused(s, "$dol"));                // (a term that starts with `$` is hex, never a name)
    CB_CHECK_EQ(ev(s, "nowhere+1", 0, true), 1);
    CB_CHECK(refused(s, "$"));                   // (a `$` alone is a number with no digits)
    CB_CHECK(refused(s, "2*3"));
    CB_CHECK(refused(s, "<5"));
    CB_CHECK(refused(s, "%101"));
    CB_CHECK(refused(s, "(1)"));
    CB_CHECK(refused(s, "1F"));
    CB_CHECK(refused(s, "0x"));
    CB_CHECK(refused(s, "1 2"));
    CB_CHECK(refused(s, ""));
    CB_CHECK(refused(s, "nowhere"));
    CB_CHECK(!unknown_label(s, "nowhere"));
    CB_CHECK(says(s, "1 2", "cannot read '1 2' as a value"));
    CB_CHECK(says(s, "nowhere", "unknown name 'nowhere'"));
    CB_CHECK(says(s, "", "an operand is missing"));
});

CB_TEST("decompile.asm_expr.odyssey", [] {
    const ae::Syntax& s = ae::kOdysseySyntax;
    CB_CHECK_EQ(ev(s, "$1F"), 31);
    CB_CHECK_EQ(ev(s, "0x1F"), 31);
    CB_CHECK_EQ(ev(s, "%101"), 5);
    CB_CHECK_EQ(ev(s, "loop+2"), 0x1236);
    CB_CHECK_EQ(ev(s, "<loop"), 0x34);
    CB_CHECK_EQ(ev(s, ">loop"), 0x12);
    CB_CHECK_EQ(ev(s, ">$1234 + 1"), 0x13);      // (the byte of one term, then the sum)
    CB_CHECK_EQ(ev(s, "$"), 13);                 // `$` alone is looked up as a name
    CB_CHECK_EQ(ev(s, "nowhere", 0, true), 0);
    CB_CHECK_EQ(ev(s, "nowhere+<loop", 0, true), 0x34);
    CB_CHECK(refused(s, "nowhere"));
    CB_CHECK(!unknown_label(s, "nowhere"));
    CB_CHECK(refused(s, "2*3"));
    CB_CHECK(refused(s, "(1)"));
    CB_CHECK(refused(s, "1F"));
    CB_CHECK(refused(s, "5%3"));
    CB_CHECK(refused(s, "<"));
    CB_CHECK(refused(s, "1 2"));
    CB_CHECK(refused(s, ""));
    CB_CHECK(says(s, "1F", "cannot read '1F' as a number"));
});
