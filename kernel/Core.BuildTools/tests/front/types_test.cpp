// The front end's types, scopes and diagnostics (build/front).
#include "build/front/unit.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

QualifiedType at(const Type* t, Distance d) {
    QualifiedType q(t);
    q.qualifiers.distance = d;
    return q;
}

}  // namespace

CB_TEST("front_types.sizes_follow_the_target", [] {
    Unit small(Target::bits16(Model::Medium)), wide(Target::bits32());
    const auto size = [](Unit& u, TypeKind k) { return static_cast<int>(u.types.size_of(u.types.basic(k))); };
    CB_CHECK_EQ(size(small, TypeKind::Int), 2);
    CB_CHECK_EQ(size(wide, TypeKind::Int), 4);
    CB_CHECK_EQ(size(small, TypeKind::LongDouble), 10);
    CB_CHECK_EQ(size(wide, TypeKind::LongDouble), 8);
    const Type* c = small.types.basic(TypeKind::Char);
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.pointer_to(c))), 2);       // (/AM: data near, code far)
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.pointer_to(at(c, Distance::Far)))), 4);
    FunctionType f;
    f.result = c;
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.pointer_to(small.types.function(f)))), 4);
    f.distance = Distance::Near;
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.pointer_to(small.types.function(f)))), 2);
    QualifiedType based(c);
    based.qualifiers.based = small.types.based({});
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.pointer_to(based))), 2);
    CB_CHECK_EQ(static_cast<int>(small.types.size_of(small.types.array_of(small.types.basic(TypeKind::Long), 5))), 20);
});

CB_TEST("front_types.each_type_is_there_once", [] {
    Unit u(Target::bits16());
    const Type* i = u.types.basic(TypeKind::Int);
    CB_CHECK(u.types.pointer_to(i) == u.types.pointer_to(i));
    CB_CHECK(u.types.pointer_to(i) != u.types.pointer_to(at(i, Distance::Far)));
    FunctionType f;
    f.result = i;
    f.parameters = {i, u.types.pointer_to(i)};
    CB_CHECK(u.types.function(f) == u.types.function(f));
    const FunctionType* first = u.types.function(f);
    f.variadic = true;
    CB_CHECK(u.types.function(f) != first);
    CB_CHECK(u.arena.name("x") == u.arena.name("x"));
});

CB_TEST("front_types.operands_are_made_the_same", [] {
    Unit a(Target::bits16()), b(Target::bits32());
    const auto common = [](Unit& u, TypeKind x, TypeKind y) { return text_of(u.types.common(u.types.basic(x), u.types.basic(y))); };
    CB_CHECK_EQ(common(a, TypeKind::Char, TypeKind::UnsignedChar), "int");
    CB_CHECK_EQ(common(a, TypeKind::UnsignedShort, TypeKind::Int), "unsigned int");
    CB_CHECK_EQ(common(b, TypeKind::UnsignedShort, TypeKind::Int), "int");
    CB_CHECK_EQ(common(a, TypeKind::UnsignedInt, TypeKind::Long), "long");
    CB_CHECK_EQ(common(b, TypeKind::UnsignedInt, TypeKind::Long), "unsigned long");
    CB_CHECK_EQ(common(b, TypeKind::Int64, TypeKind::UnsignedLong), "__int64");
    CB_CHECK_EQ(common(b, TypeKind::Float, TypeKind::Int64), "float");
});

CB_TEST("front_types.a_type_is_written_as_in_c", [] {
    Unit u(Target::bits16());
    const Type* i = u.types.basic(TypeKind::Int);
    QualifiedType far_text = at(u.types.basic(TypeKind::Char), Distance::Far);
    far_text.qualifiers.is_const = true;
    CB_CHECK_EQ(text_of(u.types.pointer_to(far_text), "p"), "const char _far *p");
    FunctionType f;
    f.result = i;
    f.parameters = {i};
    f.convention = Convention::Pascal;
    f.distance = Distance::Far;
    CB_CHECK_EQ(text_of(u.types.function(f), "f"), "int _far _pascal f(int)");
    CB_CHECK_EQ(text_of(u.types.pointer_to(u.types.function(f)), "p"), "int (_far _pascal *p)(int)");
    CB_CHECK_EQ(text_of(u.types.array_of(u.types.pointer_to(i), 3), "a"), "int *a[3]");
    CB_CHECK_EQ(text_of(u.types.pointer_to(u.types.array_of(i, 3))), "int (*)[3]");
});

CB_TEST("front_types.a_name_is_found_in_its_scope", [] {
    Unit u(Target::bits16());
    auto* x = u.arena.make<VariableDeclaration>();
    x->name = u.arena.name("x");
    auto* tag = u.arena.make<ClassDeclaration>();
    tag->name = x->name;
    u.file_scope->add(x);
    u.file_scope->add_tag(tag);
    CB_CHECK(u.file_scope->find(x->name) == x);
    CB_CHECK(u.file_scope->find_tag(x->name) == tag);
    CB_CHECK(u.file_scope->find(u.arena.name("y")) == nullptr);
    CB_CHECK(as<VariableDeclaration>(u.file_scope->find(x->name)) == x);
    CB_CHECK(as<ClassDeclaration>(u.file_scope->find(x->name)) == nullptr);
});

CB_TEST("front_types.what_is_said_and_what_is_not", [] {
    Unit u(Target::bits16());
    const Position at{u.files.add("a.c"), 12, 3};
    u.diagnostics.error(at, 2065, "'x' : undeclared identifier");
    CB_CHECK_EQ(u.diagnostics.text_of(u.diagnostics.all()[0]), "a.c(12) : error C2065: 'x' : undeclared identifier");
    u.diagnostics.warning(at, 4100, 4, "unreferenced");
    CB_CHECK_EQ(u.diagnostics.all().size(), std::size_t{1});        // (/W1)
    u.diagnostics.treat(4761, Diagnostics::Treatment::Disabled);
    u.diagnostics.warning(at, 4761, 1, "integral size mismatch");
    CB_CHECK_EQ(u.diagnostics.all().size(), std::size_t{1});
    {
        const Diagnostics::Silence silence(u.diagnostics);
        u.diagnostics.error(at, 2059, "syntax error");
        CB_CHECK(silence.failed());
    }
    CB_CHECK_EQ(u.diagnostics.errors(), std::size_t{1});
});

CB_TEST("front_types.what_leads_to_a_far_class_is_far", [] {
    Unit u(Target::bits16(Model::Small));
    ClassDeclaration near_one, far_one;
    far_one.distance = Distance::Far;
    const ClassType *n = u.types.class_type(&near_one), *f = u.types.class_type(&far_one);
    CB_CHECK_EQ(static_cast<int>(u.types.size_of(u.types.pointer_to(n))), 2);
    CB_CHECK_EQ(static_cast<int>(u.types.size_of(u.types.pointer_to(f))), 4);
    CB_CHECK_EQ(static_cast<int>(u.types.size_of(u.types.pointer_to(at(f, Distance::Near)))), 2);
    CB_CHECK(u.types.pointer_to(f) == u.types.pointer_to(at(f, Distance::Far)));
    CB_CHECK(u.types.reference_to(f) == u.types.reference_to(at(f, Distance::Far)));
});

CB_TEST("front_types.pointers_to_members_grow_with_the_bases", [] {
    Unit u(Target::bits16(Model::Small));
    ClassDeclaration c;
    const ClassType* type = u.types.class_type(&c);
    FunctionType like;
    like.result = u.types.basic(TypeKind::Int);
    const Type *function = u.types.member_pointer(type, u.types.function(like)), *member = u.types.member_pointer(type, u.types.basic(TypeKind::Int));
    const auto words = [&](const Type* t, Inheritance how) {
        c.inheritance = how;
        return static_cast<int>(u.types.size_of(t)) / 2;
    };
    CB_CHECK_EQ(words(function, Inheritance::Single), 1);
    CB_CHECK_EQ(words(function, Inheritance::Multiple), 2);
    CB_CHECK_EQ(words(function, Inheritance::Virtual), 3);
    CB_CHECK_EQ(words(function, Inheritance::Unspecified), 4);
    CB_CHECK_EQ(words(member, Inheritance::Single), 1);
    CB_CHECK_EQ(words(member, Inheritance::Multiple), 1);
    CB_CHECK_EQ(words(member, Inheritance::Virtual), 2);
    CB_CHECK_EQ(words(member, Inheritance::Unspecified), 3);
});
