// Tests of #pragma pointers_to_members and #pragma vtordisp and their switches: sizes and errors as cl 2.0 and 4.0 have
// them.
#include "core/testing.hpp"
#include "cplusplus_reading.hpp"

namespace cb::build::front::cplusplus {
namespace {

const std::string kClasses = "struct S { int a; void f(); }; struct M2 { int b; }; struct Mu : S, M2 { int c; };\n"
                             "struct Vi : virtual S { int d; }; struct Un;\n";

Target with(int version, std::string_view switches) {
    Target t = Target::of_switches(switches, version == 800 ? Machine::Bits16 : Machine::Bits32);
    t.version = version;
    t.language = Language::Cpp;
    return t;
}

// The sizes of the variables a, b, c ... of a source, or the numbers of what was said when it was wrong.
std::string sizes(const std::string& source, const Target& target) {
    Reading r(source, target);
    if (r.unit.diagnostics.errors() != 0) return r.numbers();
    std::string out;
    for (const char* name : {"a", "b", "c", "d", "e", "f", "g", "h"})
        if (const auto* const v = as<VariableDeclaration>(r.find(name)))
            out += (out.empty() ? "" : " ") + std::to_string(r.unit.types.size_of(v->type));
    return out;
}

CB_TEST("front.cplusplus.representations.switches", [] {
    const std::string known = kClasses + "int S::*a; void (S::*b)(); int Mu::*c; void (Mu::*d)();";
    const std::string all = known + "int Vi::*e; void (Vi::*f)(); int Un::*g; void (Un::*h)();";
    for (const int version : {900, 1000}) {
        CB_CHECK_EQ(sizes(known, with(version, "")), "4 4 4 8");
        CB_CHECK_EQ(sizes(all, with(version, "/vmg")), "12 16 12 16 12 16 12 16");
        CB_CHECK_EQ(sizes(all, with(version, "/vmg /vmv")), "12 16 12 16 12 16 12 16");
        CB_CHECK_EQ(sizes(known, with(version, "/vmg /vmm")), "4 8 4 8");
        CB_CHECK_EQ(sizes(known, with(version, "/vmm")), "4 4 4 8"); // (nothing without /vmg)
        CB_CHECK_EQ(sizes(known, with(version, "/vmg /vms")), "2287");
    }
});

CB_TEST("front.cplusplus.representations.pragma", [] {
    const std::string single = "\n#pragma pointers_to_members(full_generality, single_inheritance)\n";
    const std::string multiple = "\n#pragma pointers_to_members(full_generality, multiple_inheritance)\n";
    const std::string general = "\n#pragma pointers_to_members(full_generality, virtual_inheritance)\n";
    const std::string best = "\n#pragma pointers_to_members(best_case)\n";
    for (const int version : {900, 1000}) {
        const Target target = with(version, "");
        CB_CHECK_EQ(sizes(kClasses + multiple + "void (Un::*a)(); void (S::*b)();", target), "8 8");
        CB_CHECK_EQ(sizes(kClasses + general + "void (S::*a)();", target), "16");
        CB_CHECK_EQ(sizes(kClasses + single + "int Mu::*a;", target), "2287");
        CB_CHECK_EQ(sizes(kClasses + single + "int Un::*a; struct Un : S, M2 {};", target), "2287");
        // The first pointer fixes the form of its class.
        CB_CHECK_EQ(sizes(kClasses + "void (S::*a)();" + multiple + "void (S::*b)(); void (M2::*c)();", target),
                    "4 4 8");
        // One pragma may repeat another, and say something else than the switch, but not than the other.
        CB_CHECK_EQ(sizes(kClasses + multiple + multiple + "void (S::*a)();", target), "8");
        CB_CHECK_EQ(sizes(kClasses + best + "void (S::*a)();", with(version, "/vmg")), "4");
        CB_CHECK_EQ(sizes(kClasses + multiple + best, target), "2285");
        // The words of a class.
        CB_CHECK_EQ(sizes("struct __single_inheritance K; void (K::*a)();" + multiple + "void (K::*b)();", target),
                    "4 4");
        CB_CHECK_EQ(sizes(kClasses + "struct __multiple_inheritance K; struct K { int z; };", target), "2292");
    }
    // Where it is fixed: with 2.0 when the type is written, with 4.0 when its size is needed.
    const std::string later = kClasses + "typedef void (S::*F)();" + multiple + "F a;";
    CB_CHECK_EQ(sizes(later, with(900, "")), "4");
    CB_CHECK_EQ(sizes(later, with(1000, "")), "8");
    // What the pragma does not have is refused.
    CB_CHECK(Reading("#pragma pointers_to_members(any)\n").said().find("not compiled") != std::string::npos);
    CB_CHECK(Reading("#pragma vtordisp(perhaps)\n").said().find("not compiled") != std::string::npos);
});

CB_TEST("front.cplusplus.representations.words_before_virtual_bases", [] {
    const std::string source = "struct V { int v; virtual int f(); };\n"
                               "struct A : virtual V { int k; A(); int f(); } a;\n#pragma vtordisp(off)\n"
                               "struct B : virtual V { int k; B(); int f(); } b;\n"
                               "struct C : A { int z; C(); int f(); } c;\n#pragma vtordisp(on)\n"
                               "struct D : B { int z; D(); int f(); } d;\n#pragma vtordisp()\n"
                               "struct E : virtual V { int k; E(); int f(); } e;\n";
    CB_CHECK_EQ(sizes(source, with(900, "")), "20 16 24 24 20");
    CB_CHECK_EQ(sizes(source, with(1000, "")), "20 16 24 24 20");
    CB_CHECK_EQ(sizes(source, with(900, "/vd0")), "20 16 24 24 20"); // (2.0 takes no notice of it)
    CB_CHECK_EQ(sizes(source, with(1000, "/vd0")), "16 16 20 24 16");
});

CB_TEST("front.cplusplus.representations.a_members_address_behind_a_cast", [] {
    const std::string source = "struct A { int a; }; struct B : A { int b; }; int n;\n";
    CB_CHECK_EQ(Reading(source + "int B::*p = (int B::*)&A::a, B::*q = (int B::*)(&A::a);").said(), "");
    CB_CHECK(Reading(source + "int f() { return (n) & A::a; }").numbers().starts_with("2597"));
});

} // namespace
} // namespace cb::build::front::cplusplus
