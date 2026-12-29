// Classes for tests, made by hand as the parser makes them.
#pragma once

#include <cstdint>
#include <initializer_list>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front::cplusplus {

struct Base {
    ClassDeclaration* type;
    bool is_virtual = false;
};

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
        type.result = unit.types.basic(TypeKind::Void);
        if (takes_int) type.parameters.push_back(unit.types.basic(TypeKind::Int));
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

} // namespace cb::build::front::cplusplus
