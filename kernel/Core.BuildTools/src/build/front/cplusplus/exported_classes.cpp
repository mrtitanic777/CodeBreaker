// class __declspec(dllexport) C and class __declspec(dllimport) C.
//
// A module that exports a class gives all of it: what is written, what the compiler makes of it whether this module
// needs it or not, and the tables. One that imports it makes nothing of it: it calls what the other module has, and
// takes the tables from there. (Measured with 2.0 and 4.0, which do the same.)
//
// class __export C, in 16 bits: only what the module needs is made, and the inline virtual functions somebody wrote;
// all of that is exported. A user has no word for it, and makes such functions once more. (Measured with 1.52c.)
#include <algorithm>
#include <functional>
#include <vector>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"

namespace cb::build::front::cplusplus {

namespace {

// The function that copies an object of the class: its constructor or its operator =.
using CopierOf = FunctionDeclaration* (*)(const ClassDeclaration&);

const ClassDeclaration* class_in(QualifiedType type) {
    while (const auto* const array = as<ArrayType>(type.type)) type = array->element;
    return class_of(type);
}

// Whether a copy that nobody wrote can be made: not when a base or a member keeps its own one to itself, and nothing is
// assigned to a constant or a reference.
bool can_be_made(const ClassDeclaration& c, CopierOf copier, bool assigns) {
    const auto part_allows = [&](const ClassDeclaration* part, bool is_base) {
        const FunctionDeclaration* const f = part != nullptr ? copier(*part) : nullptr;
        if (f == nullptr) return true;
        if (f->is_implicit) return can_be_made(*part, copier, assigns);
        return f->access == Access::Public || f->access == Access::None || (is_base && f->access == Access::Protected);
    };
    if (!std::ranges::all_of(c.bases, [&](const BaseClass& b) { return part_allows(class_of(b.type), true); }))
        return false;
    return std::ranges::all_of(c.in_order, [&](const Declaration* d) {
        const auto* const field = as<FieldDeclaration>(d);
        if (field == nullptr) return true;
        QualifiedType type = field->type;
        while (const auto* const array = as<ArrayType>(type.type)) type = array->element;
        if (assigns && (type->kind == TypeKind::Reference || (type.qualifiers.is_const && !type->is_class())))
            return false;
        return part_allows(class_in(type), false);
    });
}

bool has_values_for_all(const FunctionDeclaration& f, std::size_t from) {
    return f.parameters.size() > from && f.parameters[from]->default_value != nullptr;
}

} // namespace

void Lowering::export_classes(const Scope& scope) {
    const std::vector<Declaration*> all = scope.all();
    for (Declaration* const d : all) {
        if (const auto* const n = as<NamespaceDeclaration>(d); n != nullptr && n->members != nullptr)
            export_classes(*n->members);
        auto* const c = as<ClassDeclaration>(d);
        if (c == nullptr || !c->is_defined || c->members == nullptr || c->made_from != nullptr) continue;
        export_classes(*c->members);
        if (c->attributes.is_export) export_class(*c);
    }
}

void Lowering::export_class(ClassDeclaration& c) {
    // (what is made of the class is marked as exported where it is made)
    if (unit_.target.is_16()) {
        for (Declaration* const d : c.members->all())
            for (FunctionDeclaration* const f : functions_of(d))
                if (f->of == &c && f->is_inline && f->is_virtual && f->is_defined && !f->is_implicit) need(*f);
        return;
    }
    for (Declaration* const d : c.members->all()) {
        for (FunctionDeclaration* const f : functions_of(d)) {
            const bool is_constructor = f->special == SpecialMember::Constructor;
            if (f->is_implicit) {
                if (is_constructor && is_trivial(*f)) continue;
                if (is_copy_constructor(*f) && !can_be_made(c, copy_constructor_of, false)) continue;
                if (f->op == Operator::Assign && !can_be_made(c, assignment_of, true)) continue;
            }
            if (f->of != &c || (f->is_pure && !f->is_defined)) continue;
            if (f->is_implicit || f->is_defined) need(*f);
            if (!is_constructor || f->is_implicit) continue;
            if (is_copy_constructor(*f)) {
                if (has_values_for_all(*f, 1)) closure(*f, true);
            } else if (has_values_for_all(*f, 0)) {
                closure(*f, false);
            }
        }
    }
    if (destructor_of(c) != nullptr) {
        deleting_destructor(c, false);
        deleting_destructor(c, true);
        if (!c.virtual_bases.empty()) whole_destructor(c);
    }
    for (const VirtualTable& t : virtual_tables(c, unit_.target)) virtual_table(c, t);
    for (const VirtualBaseTable& t : virtual_base_tables(c)) virtual_base_table(c, t);
}

VariableDeclaration* Lowering::imported_table(const std::string& name, const Type* element, std::size_t count) {
    Qualifiers constant;
    constant.is_const = true;
    VariableDeclaration* const v =
        c_.data(name, unit_.types.array_of({element, constant}, static_cast<std::uint32_t>(count)));
    v->is_defined = false;
    v->attributes.is_import = true;
    v->storage = Storage::Extern;
    known_.insert(v);
    done_.insert(v);
    own_data_[name] = v;
    return v;
}

} // namespace cb::build::front::cplusplus
