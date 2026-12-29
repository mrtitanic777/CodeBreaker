// Tests of where things are in objects (build/front/layout.hpp, build/front/cplusplus/class_layout.hpp). The numbers
// are what Visual C++ gave the classes that stand beside them.
#include "build/front/cplusplus/class_layout.hpp"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "build/front/layout.hpp"
#include "build/front/unit.hpp"
#include "core/testing.hpp"

namespace cb::build::front::cplusplus {
namespace {

using enum TypeKind;

struct Base {
    ClassDeclaration* type;
    bool is_virtual = false;
};

// Classes made by hand, as the parser will.
struct Classes {
    Unit unit;
    explicit Classes(const Target& target) : unit(target) {}

    ClassDeclaration* begin(const char* name, std::initializer_list<Base> bases = {}) {
        auto* const c = unit.arena.make<ClassDeclaration>();
        c->name = unit.arena.name(name);
        c->type = unit.types.class_type(c);
        for (const Base& b : bases) {
            BaseClass base;
            base.type = b.type->type;
            base.is_virtual = b.is_virtual;
            c->bases.push_back(base);
        }
        return c;
    }
    FunctionDeclaration* function(ClassDeclaration* c, const char* name, bool is_virtual, bool takes_int = false) {
        auto* const f = unit.arena.make<FunctionDeclaration>();
        f->name = unit.arena.name(name);
        f->of = c;
        f->is_virtual = is_virtual;
        FunctionType type;
        type.result = unit.types.basic(Void);
        if (takes_int) type.parameters.push_back(unit.types.basic(Int));
        f->type = unit.types.function(type);
        c->in_order.push_back(f);
        return f;
    }
    FieldDeclaration* field(ClassDeclaration* c, QualifiedType type, int bits = -1) {
        auto* const f = unit.arena.make<FieldDeclaration>();
        f->type = type;
        f->of = c;
        f->is_bit_field = bits >= 0;
        f->bit_width = static_cast<std::uint8_t>(bits >= 0 ? bits : 0);
        c->in_order.push_back(f);
        return f;
    }
    FieldDeclaration* field(ClassDeclaration* c, TypeKind kind, int bits = -1) {
        return field(c, unit.types.basic(kind), bits);
    }
    ClassDeclaration* end(ClassDeclaration* c) {
        lay_out(*c, unit.types);
        return c;
    }
};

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

} // namespace
} // namespace cb::build::front::cplusplus
