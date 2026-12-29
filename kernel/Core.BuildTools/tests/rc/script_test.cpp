// The way of a resource script to the words of its statements: the preprocessor and the reader.
#include "build/rc/preprocess.hpp"
#include "build/rc/reader.hpp"
#include "build/rc/script_text.hpp"
#include "core/testing.hpp"

namespace rc = cb::build::rc;

namespace {

rc::Options for_32() {
    rc::Options o;
    o.is_32 = true;
    return o;
}

std::optional<cb::Bytes> file(const std::string& name) {
    if (name == "a.h") return cb::to_bytes("#define FIVE 5\ntypedef struct { char *s; } it's; /* \" */\n#define TWO(x) x, \\\n  x\n");
    if (name == "b.dlg") return cb::to_bytes("FROM_DLG FIVE\n");
    return std::nullopt;
}

rc::Preprocessed through(const std::string& script, const rc::Options& options = {}) { return rc::preprocess(script, "s.rc", {{"X=7"}, {}}, options, file); }

rc::Reader after(const std::string& script, const rc::Options& options = {}) { return {through(script, options).text.value_or("?"), "s.rc", options}; }

std::uint32_t number(const std::string& script, const rc::Options& options = {}) { return rc::Reader(script, "s.rc", options).expression().value; }

}  // namespace

CB_TEST("rc.of_a_header_only_the_directives_count", [] {
    rc::Reader in = after("#include \"a.h\"\nrcinclude b.dlg\nTWO(X)\n#ifdef RC_INVOKED\nYES\n#endif\n");
    CB_CHECK_EQ(in.raw_word(), "FROM_DLG");
    CB_CHECK_EQ(in.expression().value, 5u);
    CB_CHECK_EQ(in.expression().value, 7u);
    CB_CHECK(in.skip_comma());
    CB_CHECK_EQ(in.expression().value, 7u);
    CB_CHECK_EQ(in.raw_word(), "YES");
    CB_CHECK(in.at_end());
    CB_CHECK(rc::is_header("D:\\X\\WINDOWS.H") && rc::is_header("a.c") && !rc::is_header("a.hpp") && !rc::is_header("a.h/b"));
});

CB_TEST("rc.an_include_that_is_not_there_is_said_as_rc_says_it", [] {
    CB_CHECK(!through("\n#include \"no.h\"\n").text.has_value());
    CB_CHECK_EQ(through("\n#include \"no.h\"\n").said.at(0), "s.rc(2) : fatal error C1024: cannot open include file 'no.h'");
    CB_CHECK_EQ(through("\n#include \"no.h\"\n", for_32()).said.at(0), "s.rc(2) : fatal error RC1015: cannot open include file 'no.h'.");
});

CB_TEST("rc.a_text_keeps_what_c_would_change", [] {
    CB_CHECK_EQ(after("\"a\"\"b\\x41\\101\\\\ ?\?/ // ; /*\"").text().narrow, "a\"bAA\\ ?\?/ // ; /*");
    CB_CHECK_EQ(after("\"X\\a\\q\"").text().narrow, "X\b");
    CB_CHECK_EQ(after("\"a\n   b\"").text().narrow, "a \nb");
    CB_CHECK_EQ(after("\"a\\\n   b\"").text().narrow, "a\nb");
    CB_CHECK_EQ(after("\"a\\\n   b\"", for_32()).text().narrow, "ab");
    CB_CHECK_EQ(after(" \"a\tb\"").text().narrow, "a     b");
    CB_CHECK(after("L\"\\x263A\\x41\"", for_32()).text().wide == u"\x263A" u"A");
    CB_CHECK(after("\"\\200\"", for_32()).text().characters(1252) == u"\x20AC");
});

// (measured: the preprocessor of Microsoft's RC reads the first line of a text as a text, the others as code)
CB_TEST("rc.macros_count_in_the_later_lines_of_a_text", [] {
    CB_CHECK_EQ(after("\"a X\nX  X /* c */ b\"").text().narrow, "a X \n7  7  b");
    CB_CHECK_EQ(after("\"\nXX X1 1X X.X don't X isn't X\"").text().narrow, " \nXX X1 17 7.7 don't X isn't 7");
    CB_CHECK_EQ(after("#define F(a) <a>\n\"\nF(1) F (2) F (c)  1995 G(a  b) F\"").text().narrow, " \n<1> <2> <c>  1995 G(a  b) F");
    CB_CHECK_EQ(after("\"\nb \"\"X\"\" // c\nX\"").text().narrow, " \nb \"7\"  \n7");
    CB_CHECK_EQ(after("#define n 5\n\"\n\\n\\\\X\"").text().narrow, " \n\n\\7");
});

CB_TEST("rc.numbers_go_from_left_to_right", [] {
    CB_CHECK_EQ(number("1 | 2 + 1 & 6"), 4u);
    CB_CHECK_EQ(number("~0x0F"), 0xFFFFFFF0u);
    CB_CHECK_EQ(number("-(2 - 5)"), 3u - 3u);              // (a minus that no digit follows is a nought of its own)
    CB_CHECK_EQ(number("0777"), 777u);
    CB_CHECK(rc::Reader("1 + 2L", "s.rc", {}).expression().is_long);
    CB_CHECK_EQ(rc::Reader("NOT 0x10 | 1", "s.rc", {}).style(0x50, rc::Say::DialogNumber), 0x41u);
});

CB_TEST("rc.a_name_is_a_number_when_it_begins_with_a_digit", [] {
    const auto name = [](const std::string& s, const rc::Options& o) { return rc::Reader(s, "s.rc", o).name(); };
    CB_CHECK(name("12 x", {}) == rc::Name(std::uint16_t{12}));
    CB_CHECK(name("abc", {}) == rc::Name(std::string("ABC")));
    CB_CHECK(name("0x10", {}) == rc::Name(std::string("0X10")));
    CB_CHECK(name("0x10", for_32()) == rc::Name(std::uint16_t{16}));
    CB_CHECK(name("1+1", for_32()) == rc::Name(std::uint16_t{51}));
    CB_CHECK(name("\"q\"", {}) == rc::Name(std::string("\"Q\"")));
});

CB_TEST("rc.a_fault_has_the_line_of_the_file_it_is_in", [] {
    const auto fault = [](const std::string& script, const rc::Options& options) -> std::string {
        rc::Reader in = after(script, options);
        try {
            in.expression(rc::Say::DataValue);
        } catch (const rc::Fault& f) {
            return rc::text_of(f, options.is_32);
        }
        return "";
    };
    CB_CHECK_EQ(fault("\n; comment \"\nFOO", {}), "s.rc(3) : error RW2001 : undefined keyword or key name: FOO");
    CB_CHECK_EQ(fault("\n/*\n*/ FOO", for_32()), "s.rc (3) : error RC2104 : undefined keyword or key name: FOO");
    CB_CHECK_EQ(fault("(1 }", {}), "s.rc(1) : error RW2002: Mismatched parentheses");
});
