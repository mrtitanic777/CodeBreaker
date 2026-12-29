#include "build/own_front.hpp"

#include "build/long_routines16.hpp"
#include "core/error.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
using namespace cb::build;

namespace {

std::string as_cl(x86cc::Target target, const std::vector<std::string>& wcc) { return text::join(own_front::switches(target, wcc), " "); }

CB_TEST("own_front.the_switches_of_wcc_are_written_as_those_of_cl", [] {
    CB_CHECK_EQ(as_cl(x86cc::Target::i86, {"-bt=dos", "-d_WINDOWS", "-mm", "-ecd", "-zu", "-zl", "-w0", "-s", "-3", "-e=20", "-j", "-os", "-oh", "-nt=CODE3", "-nc=MCODE", "f0001.c"}),
                "/c /D_WINDOWS /AMw /Gz /Zl /w /Gs /G3 /Os /Oh /NTCODE3 /NCMCODE f0001.c");
    CB_CHECK_EQ(as_cl(x86cc::Target::i386, {"-bt=nt", "-zq", "-w0", "-s", "-zastd=c99", "-ecd", "f0001.c"}), "/c /w /Gs /Gz f0001.c /J");
    CB_CHECK_EQ(as_cl(x86cc::Target::i386, {"-bt=nt", "-s", "-ecd", "-4r", "-zmss", "-oilr", "f0001.c"}), "/c /Gs /Gz /G4 /O1 /Oi f0001.c /J");
});

CB_TEST("own_front.a_switch_it_does_not_know_is_refused", [] {
    CB_CHECK_THROWS_AS(Error, as_cl(x86cc::Target::i86, {"-zfh=_helper", "f0001.c"}));
});

CB_TEST("own_front.the_routines_for_longs_are_not_for_it", [] {
    // (every kind: a shift, Open Watcom's product, a stack check, the distance of huge pointers, a float made a long, a rotation)
    for (const char* name : {"__aFlshl", "__U4M", "__aFchkstk", "__aFahdiff", "__aFftol", "__aFllrot"}) {
        const std::string source = long_routines_source({name}, true);
        CB_CHECK(!source.empty());
        CB_CHECK(!own_front::reads(x86cc::Target::i86, source));
    }
    CB_CHECK(own_front::reads(x86cc::Target::i86, "int _far f(void) { return 1; }\n"));
    CB_CHECK(own_front::reads(x86cc::Target::i386, "__declspec(naked) void f(void) { __asm ret }\n"));
});

CB_TEST("own_front.the_first_error_has_the_line_of_its_own_file", [] {
    const auto own = own_front::first_error("f0001.c\r\nf0001.c(3) : warning C4035: no value\r\nf0001.c(7) : error C2065: 'x' : undefined\r\n", "f0001.c");
    CB_CHECK(own.has_value());
    CB_CHECK_EQ(own->line, 7u);
    CB_CHECK_EQ(own->text, "C2065: 'x' : undefined");
    const auto other = own_front::first_error("f0001.c\nm.h(12) : fatal error C1001: broken\n", "f0001.c");
    CB_CHECK(other.has_value());
    CB_CHECK_EQ(other->line, 0u);
    CB_CHECK(!own_front::first_error("f0001.c\n", "f0001.c").has_value());
});

}  // namespace
