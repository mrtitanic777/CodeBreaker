// Tests of pointers to members (build/front/cplusplus/member_pointers.hpp), against what Visual C++ made of the classes
// that stand beside them.
#include "build/front/cplusplus/member_pointers.hpp"

#include "core/testing.hpp"
#include "cplusplus_classes.hpp"

namespace cb::build::front::cplusplus {
namespace {

using enum TypeKind;
using Words = std::vector<std::int32_t>;

Words member(const ClassDeclaration& c, const FieldDeclaration& f, const Target& target) {
    return words_of(pointer_to_member(c, *f.of, f.offset, c.inheritance, target), c.inheritance, false);
}
Words member(const ClassDeclaration& c, const FunctionDeclaration& f, const Target& target) {
    return words_of(pointer_to_member(c, f, c.inheritance, target), c.inheritance, true);
}
Words null(const ClassDeclaration& c, bool of_function = false) {
    return words_of(null_member_pointer(&c, c.inheritance, of_function), c.inheritance, of_function);
}

CB_TEST("front.cplusplus.member_pointers.without_virtual_bases", [] {
    Classes k(Target::bits32());
    const Target& target = k.unit.target;
    ClassDeclaration* const s =
        k.begin("S"); // struct S { int a; int b; void f(); virtual void v(); virtual void w(); };
    const FieldDeclaration* const a = k.field(s, Int);
    const FieldDeclaration* const b = k.field(s, Int);
    const FunctionDeclaration* const f = k.function(s, "f", false);
    k.function(s, "v", true);
    const FunctionDeclaration* const w = k.function(s, "w", true);
    k.end(s);
    ClassDeclaration* const t = k.begin("A"); // struct A { int x; void af(); };
    const FieldDeclaration* const x = k.field(t, Int);
    const FunctionDeclaration* const af = k.function(t, "af", false);
    k.end(t);
    const ClassDeclaration* const m = k.end(k.begin("M", {{t}, {s}}));

    CB_CHECK(member(*s, *a, target) == Words{4});
    CB_CHECK(member(*s, *f, target).empty());
    CB_CHECK_EQ(virtual_call_offset(*w, target).value_or(0), 4u);
    CB_CHECK(!virtual_call_offset(*f, target));
    CB_CHECK(null(*s) == Words{0}); // (the table's pointer is there)
    CB_CHECK(null(*t) == Words{-1});
    CB_CHECK(member(*m, *b, target) == Words{8});
    CB_CHECK(member(*m, *x, target) == Words{12});
    CB_CHECK(member(*m, *af, target) == Words{12});
    CB_CHECK(member(*m, *w, target) == Words{0});
    CB_CHECK(null(*m) == Words{0});
    CB_CHECK(null(*m, true) == Words{0});
    const auto change = change_member_pointer(*t, t->inheritance, *m, m->inheritance, target);
    CB_CHECK(change.size() == 1 && change[0].becomes == (MemberPointerValue{12, 0, 0}));

    // struct E { char q; }; struct P : E { virtual void pv(); };   (E is not at the start: two words)
    ClassDeclaration* const e = k.begin("E");
    k.field(e, Char);
    k.end(e);
    ClassDeclaration* const p = k.begin("P", {{e}});
    k.function(p, "pv", true);
    CB_CHECK(k.end(p)->inheritance == Inheritance::Multiple);
});

CB_TEST("front.cplusplus.member_pointers.with_virtual_bases", [] {
    Classes k(Target::bits32());
    const Target& target = k.unit.target;
    ClassDeclaration* const a = k.begin("A"); // struct A { int x; void af(); };
    k.field(a, Int);
    const FunctionDeclaration* const af = k.function(a, "af", false);
    k.end(a);
    ClassDeclaration* const w = k.begin("W"); // struct W { char w; void wf(); };
    k.field(w, Char);
    const FunctionDeclaration* const wf = k.function(w, "wf", false);
    k.end(w);
    ClassDeclaration* const v = k.begin("V"); // struct V { int v; };
    const FieldDeclaration* const in_v = k.field(v, Int);
    k.end(v);
    ClassDeclaration* const x5 = k.begin("X5", {{w, true}, {v, true}}); // { virtual int k(); char xx; };
    k.function(x5, "k", true);
    const FieldDeclaration* const xx = k.field(x5, Char);
    k.end(x5);
    ClassDeclaration* const y = k.begin("Y", {{a}, {x5}}); // struct Y : A, X5 { int y; void yf(); };
    const FieldDeclaration* const own = k.field(y, Int);
    const FunctionDeclaration* const yf = k.function(y, "yf", false);
    k.end(y);

    CB_CHECK(member(*y, *own, target) == (Words{16, 0}));
    CB_CHECK(member(*y, *in_v, target) == (Words{0, 8}));
    CB_CHECK(member(*y, *xx, target) == (Words{8, 0}));
    CB_CHECK(member(*y, *yf, target) == (Words{0, 0}));
    CB_CHECK(member(*y, *af, target) == (Words{12, 0}));
    CB_CHECK(member(*y, *wf, target) == (Words{0, 4}));
    CB_CHECK(null(*y) == (Words{0, -1}));
    CB_CHECK(null(*y, true) == (Words{0, 0}));
    for (const MemberPointerChange& c : change_member_pointer(*x5, x5->inheritance, *y, y->inheritance, target))
        CB_CHECK(c.becomes.offset == 0 && c.becomes.entry == c.entry); // (one table: nothing changes)

    // struct S { int a, b; virtual ... }; struct U : virtual A { int d; }; struct VM : U, S { }
    ClassDeclaration* const s = k.begin("S");
    k.function(s, "f", true);
    k.field(s, Int);
    const FieldDeclaration* const b = k.field(s, Int);
    k.end(s);
    ClassDeclaration* const u = k.begin("U", {{a, true}});
    const FieldDeclaration* const d = k.field(u, Int);
    k.end(u);
    const ClassDeclaration* const vm = k.end(k.begin("VM", {{u}, {s}}));
    CB_CHECK(member(*vm, *d, target) == (Words{4, 0}));
    CB_CHECK(member(*vm, *b, target) == (Words{-4, 0})); // (counted from U, which has the table)

    // /vmg: void (V::*)() to a function of a virtual base
    const MemberPointerValue longest = pointer_to_member(*u, *af, Inheritance::Unspecified, target);
    CB_CHECK(words_of(longest, Inheritance::Unspecified, true) == (Words{0, 0, 4}));
    CB_CHECK(words_of(null_member_pointer(u, Inheritance::Unspecified, false), Inheritance::Unspecified, false) ==
             (Words{0, 0, -1}));
});

} // namespace
} // namespace cb::build::front::cplusplus
