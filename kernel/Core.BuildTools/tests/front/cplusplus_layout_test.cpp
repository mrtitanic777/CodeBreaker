// Tests of where things are in objects (build/front/layout.hpp, build/front/cplusplus/class_layout.hpp). The numbers
// are what Visual C++ gave the classes that stand beside them.
#include "build/front/cplusplus/class_layout.hpp"

#include <cstdint>
#include <vector>

#include "core/testing.hpp"
#include "cplusplus_classes.hpp"

namespace cb::build::front::cplusplus {
namespace {

using enum TypeKind;

std::vector<std::int32_t> places(const ClassDeclaration& c, std::size_t table = 0) {
    return virtual_base_tables(c).at(table).entries;
}
using Places = std::vector<std::int32_t>;

CB_TEST("front.cplusplus.layout.bit_fields_share_a_number_of_the_same_size", [] {
    for (const bool sixteen : {true, false}) {
        Classes k(sixteen ? Target::bits16() : Target::bits32());
        // struct { int a:3; int b:5; char c:2; unsigned d:14; unsigned e:3; char f; int g:1; };
        ClassDeclaration* const c = k.begin("B1");
        k.field(c, Int, 3);
        const FieldDeclaration* const b = k.field(c, Int, 5);
        k.field(c, Char, 2);
        k.field(c, UnsignedInt, 14);
        const FieldDeclaration* const e = k.field(c, UnsignedInt, 3);
        const FieldDeclaration* const f = k.field(c, Char);
        k.field(c, Int, 1);
        k.end(c);
        CB_CHECK_EQ(int{b->bit_offset}, 3);
        CB_CHECK_EQ(int{e->bit_offset}, sixteen ? 0 : 14);
        CB_CHECK_EQ(f->offset, sixteen ? 8u : 12u);
        CB_CHECK_EQ(c->layout.size, sixteen ? 12u : 20u);
        // struct { char a; int :0; char b; int c:1; int :0; int d:1; };   (the first :0 has nothing to end)
        ClassDeclaration* const z = k.begin("B2");
        k.field(z, Char);
        k.field(z, Int, 0);
        const FieldDeclaration* const after = k.field(z, Char);
        k.field(z, Int, 1);
        k.field(z, Int, 0);
        k.field(z, Int, 1);
        k.end(z);
        CB_CHECK_EQ(after->offset, 1u);
        CB_CHECK_EQ(z->layout.size, sixteen ? 6u : 12u);
    }
});

CB_TEST("front.cplusplus.layout.a_base_with_virtual_functions_comes_first", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const a = k.begin("A");
    k.field(a, Int);
    k.field(a, Char);
    k.end(a);
    ClassDeclaration* const p = k.begin("P");
    k.function(p, "f", true);
    k.field(p, Char);
    k.end(p);
    CB_CHECK_EQ(p->layout.size, 8u);

    ClassDeclaration* const own = k.begin("D1", {{a}}); // struct D1 : A { virtual void h(); int d; };
    k.function(own, "h", true);
    const FieldDeclaration* const d = k.field(own, Int);
    k.end(own);
    CB_CHECK_EQ(own->vtable_pointer, 0);
    CB_CHECK_EQ(own->bases[0].offset, 4u);
    CB_CHECK_EQ(d->offset, 12u);

    ClassDeclaration* const second = k.begin("D3", {{a}, {p}}); // struct D3 : A, P { void f(); virtual void g(); };
    const FunctionDeclaration* const f = k.function(second, "f", false);
    const FunctionDeclaration* const g = k.function(second, "g", true);
    k.end(second);
    CB_CHECK_EQ(second->vtable_pointer, -1);
    CB_CHECK_EQ(second->bases[0].offset, 8u);
    CB_CHECK_EQ(second->bases[1].offset, 0u);
    CB_CHECK(f->is_virtual);
    CB_CHECK_EQ(f->vtable_slot, 0);
    CB_CHECK_EQ(g->vtable_slot, 1);
    CB_CHECK(second->inheritance == Inheritance::Multiple);
});

CB_TEST("front.cplusplus.layout.a_table_pointer_moves_the_rest_by_the_alignment_but_not_in_16_bits", [] {
    for (const bool sixteen : {true, false}) {
        Classes k(sixteen ? Target::bits16() : Target::bits32());
        ClassDeclaration* const c = k.begin("K3"); // struct K3 { virtual void f(); int d0; double d1; };
        k.function(c, "f", true);
        const FieldDeclaration* const d = k.field(c, Int);
        k.field(c, Double);
        k.end(c);
        CB_CHECK_EQ(d->offset, sixteen ? 2u : 8u);
        CB_CHECK_EQ(c->layout.size, sixteen ? 12u : 24u);
        ClassDeclaration* const p = k.begin("P"); // struct P { virtual void f(); char p; };
        k.function(p, "f", true);
        k.field(p, Char);
        CB_CHECK_EQ(k.end(p)->layout.size, sixteen ? 3u : 8u);
    }
});

CB_TEST("front.cplusplus.layout.empty_classes", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const e = k.end(k.begin("E"));
    ClassDeclaration* const e2 = k.end(k.begin("E2"));
    CB_CHECK_EQ(e->layout.size, 1u);
    ClassDeclaration* const c = k.begin("C", {{e}});
    const FieldDeclaration* const d = k.field(c, Char);
    k.end(c);
    CB_CHECK_EQ(d->offset, 0u);
    const ClassDeclaration* const both = k.end(k.begin("B", {{e}, {e2}}));
    CB_CHECK_EQ(both->bases[1].offset, 1u);
});

CB_TEST("front.cplusplus.layout.two_empty_classes_are_not_in_one_place", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const e = k.end(k.begin("E"));
    ClassDeclaration* const f = k.end(k.begin("F"));
    const auto with_int = [&](const char* name, std::initializer_list<Base> bases) {
        ClassDeclaration* const c = k.begin(name, bases);
        k.field(c, Int);
        return k.end(c);
    };
    ClassDeclaration* const a = with_int("A", {});
    ClassDeclaration* const ea = with_int("EA", {{e}});
    ClassDeclaration* const ff = with_int("FF", {{f}});
    CB_CHECK_EQ(k.end(k.begin("Tg", {{ea}, {ff}}))->bases[1].offset, 8u);
    CB_CHECK_EQ(k.end(k.begin("Tn", {{e}, {a}, {f}}))->bases[2].offset, 4u); // (A has none)
    CB_CHECK(places(*k.end(k.begin("T1", {{a, true}, {e, true}}))) == (Places{0, 4, 8}));
    CB_CHECK(places(*k.end(k.begin("T2", {{ea, true}, {f, true}}))) == (Places{0, 4, 12}));
});

CB_TEST("front.cplusplus.layout.virtual_bases_are_at_the_end", [] {
    for (const bool sixteen : {true, false}) {
        Classes k(sixteen ? Target::bits16() : Target::bits32());
        ClassDeclaration* const v = k.begin("V"); // struct V { int v; virtual void vf(); };
        k.field(v, Int);
        k.function(v, "vf", true);
        k.end(v);
        ClassDeclaration* const w = k.begin("W"); // struct W { char w; };
        k.field(w, Char);
        k.end(w);
        ClassDeclaration* const x1 = k.begin("X1", {{v, true}}); // struct X1 : virtual V { int x; };
        k.field(x1, Int);
        k.end(x1);
        ClassDeclaration* const x4 = k.begin("X4", {{w, true}}); // struct X4 : virtual W { char x; };
        k.field(x4, Char);
        k.end(x4);
        CB_CHECK_EQ(x4->layout.size, sixteen ? 4u : 9u); // (nothing makes it whole)
        ClassDeclaration* const x5 = k.begin("X5", {{w, true}, {v, true}});
        k.function(x5, "k", true);
        k.field(x5, Char);
        k.end(x5);
        CB_CHECK(places(*x5) == (sixteen ? Places{-2, 3, 4} : Places{-4, 8, 12}));
        ClassDeclaration* const y = k.begin("Y1", {{x1}, {x4}}); // struct Y1 : X1, X4 { int y; };
        k.field(y, Int);
        k.end(y);
        CB_CHECK_EQ(y->layout.size, sixteen ? 15u : 29u);
        CB_CHECK(places(*y, 0) == (sixteen ? Places{0, 10, 14} : Places{0, 20, 28}));
        CB_CHECK(places(*y, 1) == (sixteen ? Places{0, 10} : Places{0, 20}));
        CB_CHECK(virtual_base_tables(*y)[1].name == std::vector<const ClassDeclaration*>{x4});
        CB_CHECK(y->inheritance == Inheritance::Virtual);
    }
});

CB_TEST("front.cplusplus.layout.overriders_and_the_way_into_them", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const m1 = k.begin("M1");
    k.function(m1, "f", true);
    k.end(m1);
    ClassDeclaration* const m2 = k.begin("M2");
    k.function(m2, "f", true);
    k.function(m2, "g", true);
    k.end(m2);
    ClassDeclaration* const m = k.begin("M", {{m1}, {m2}}); // struct M : M1, M2 { void f(); void g(); };
    FunctionDeclaration* const f = k.function(m, "f", false);
    FunctionDeclaration* const g = k.function(m, "g", false);
    k.end(m);
    const std::vector<VirtualTable> tables = virtual_tables(*m, k.unit.target);
    CB_CHECK_EQ(tables.size(), 2u);
    CB_CHECK(tables[0].name == std::vector<const ClassDeclaration*>{m1});
    CB_CHECK(tables[0].entries[0].function == f && tables[0].entries[0].is_direct());
    CB_CHECK(tables[1].entries[0].function == f && tables[1].entries[0].adjust == 4);
    CB_CHECK(tables[1].entries[1].function == g && tables[1].entries[1].is_direct());
    CB_CHECK_EQ(this_offset(*f), 0u);
    CB_CHECK_EQ(this_offset(*g), 4u); // (it is called with the address of its M2)
});

CB_TEST("front.cplusplus.layout.a_word_says_how_far_a_virtual_base_is_while_constructors_run", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const v = k.begin("V");
    k.field(v, Int);
    k.function(v, "vf", true);
    k.end(v);
    const auto derived = [&](const char* name, bool constructor) {
        ClassDeclaration* const x = k.begin(name, {{v, true}});
        x->has_constructor = constructor;
        k.function(x, "vf", false);
        k.field(x, Int);
        return k.end(x);
    };
    const ClassDeclaration* const plain = derived("X2", false);
    const ClassDeclaration* const with = derived("X3", true);
    CB_CHECK_EQ(plain->layout.size, 16u);
    CB_CHECK(places(*plain) == (Places{0, 8}));
    CB_CHECK_EQ(with->layout.size, 20u);
    CB_CHECK(places(*with) == (Places{0, 12}));
    const VirtualEntry entry = virtual_tables(*with, k.unit.target)[0].entries[0];
    CB_CHECK_EQ(entry.displacement.value_or(0), -4);
    CB_CHECK_EQ(entry.adjust, 0);
});

CB_TEST("front.cplusplus.layout.empty_bases_and_the_pointer_behind_the_base_written_last", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const e = k.end(k.begin("E"));
    ClassDeclaration* const f = k.end(k.begin("F"));
    ClassDeclaration* const g = k.begin("G", {{e}, {f}}); // struct G : E, F { char c; };
    const FieldDeclaration* const c = k.field(g, Char);
    k.end(g);
    CB_CHECK_EQ(c->offset, 1u); // (two empty objects do not share a place)
    CB_CHECK_EQ(g->layout.size, 2u);
    const auto with_int = [&](const char* name, bool is_virtual) {
        ClassDeclaration* const x = k.begin(name);
        if (is_virtual) k.function(x, "f", true);
        k.field(x, Int);
        return k.end(x);
    };
    ClassDeclaration* const i = with_int("I", false);
    ClassDeclaration* const v = with_int("V", false);
    ClassDeclaration* const p = with_int("P", true);
    ClassDeclaration* const w = k.begin("W", {{i}, {v, true}, {p}}); // struct W : I, virtual V, P { char w; };
    const FieldDeclaration* const last = k.field(w, Char);
    k.end(w);
    CB_CHECK_EQ(w->vbase_pointer, 8);
    CB_CHECK_EQ(w->bases[0].offset, 12u);
    CB_CHECK_EQ(last->offset, 16u);
    CB_CHECK_EQ(w->layout.size, 24u);
});

CB_TEST("front.cplusplus.layout.only_the_first_way_to_a_virtual_base_minds_its_displacement", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const d = k.begin("D"); // struct D { virtual void h(); virtual void f(); int d; };
    k.function(d, "h", true);
    k.function(d, "f", true);
    k.field(d, Int);
    k.end(d);
    ClassDeclaration* const m1 = k.end(k.begin("M1", {{d, true}}));
    ClassDeclaration* const m2 = k.begin("M2", {{d, true}}); // struct M2 : virtual D { M2(); void f(); };
    m2->has_constructor = true;
    k.function(m2, "f", false);
    k.end(m2);
    const auto last_entry = [&](const char* name, ClassDeclaration* first, ClassDeclaration* second) {
        ClassDeclaration* const a = k.begin(name, {{first}, {second}}); // struct A : ... { A(); virtual void z(); };
        a->has_constructor = true;
        k.function(a, "z", true);
        k.end(a);
        return virtual_tables(*a, k.unit.target).back().entries.at(1);
    };
    CB_CHECK(last_entry("A1", m1, m2).is_direct());
    const VirtualEntry entry = last_entry("A2", m2, m1);
    CB_CHECK_EQ(entry.adjust, 4);
    CB_CHECK_EQ(entry.displacement.value_or(0), -4);
});

CB_TEST("front.cplusplus.layout.overloads_stand_together_the_last_first", [] {
    Classes k(Target::bits32());
    ClassDeclaration* const c = k.begin("C"); // { virtual void a(); virtual void b(); virtual void a(int); };
    const FunctionDeclaration* const first = k.function(c, "a", true);
    const FunctionDeclaration* const b = k.function(c, "b", true);
    const FunctionDeclaration* const last = k.function(c, "a", true, true);
    k.end(c);
    CB_CHECK_EQ(last->vtable_slot, 0);
    CB_CHECK_EQ(first->vtable_slot, 1);
    CB_CHECK_EQ(b->vtable_slot, 2);
});

CB_TEST("front.cplusplus.layout.a_destructor_alone_needs_no_word_before_a_virtual_base", [] {
    for (const bool sixteen : {true, false}) {
        Classes k(sixteen ? Target::bits16() : Target::bits32());
        ClassDeclaration* const b = k.begin("B"); // struct B { int a; virtual void f(); virtual ~B(); };
        k.field(b, Int);
        k.function(b, "f", true);
        k.function(b, "~", true)->special = SpecialMember::Destructor;
        k.end(b);
        // struct D : virtual B { ~D(); void f(); int c; };
        const auto size = [&](const char* name, bool has_destructor, bool has_function) {
            ClassDeclaration* const c = k.begin(name, {{b, true}});
            if (has_destructor) k.function(c, "~", false)->special = SpecialMember::Destructor;
            c->has_destructor = has_destructor;
            if (has_function) k.function(c, "f", false);
            k.field(c, Int);
            return k.end(c)->layout.size;
        };
        CB_CHECK_EQ(size("D1", false, true), sixteen ? 8u : 16u);
        CB_CHECK_EQ(size("D3", true, false), sixteen ? 8u : 16u);
        CB_CHECK_EQ(size("D4", true, true), sixteen ? 10u : 20u);
    }
});

} // namespace
} // namespace cb::build::front::cplusplus
