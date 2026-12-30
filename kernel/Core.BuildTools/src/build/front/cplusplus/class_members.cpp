// What is found in classes, and the members they get when nobody writes them (see class_members.hpp).
#include "build/front/cplusplus/class_members.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "build/front/cplusplus/class_layout.hpp"

namespace cb::build::front::cplusplus {

Name constructor_name(Arena& arena) {
    return arena.name("{constructor}");
}
Name destructor_name(Arena& arena) {
    return arena.name("{destructor}");
}
Name conversion_name(Arena& arena) {
    return arena.name("{conversion}");
}
Name operator_name(Arena& arena, Operator op) {
    static constexpr std::array<std::string_view, 43> kTexts{
        "",   "new", "delete", "()", "[]", "->", "->*", ",",  "+",  "-",  "*",  "/",  "%",  "^",
        "&",  "|",   "~",      "!",  "<<", ">>", "=",   "+=", "-=", "*=", "/=", "%=", "^=", "&=",
        "|=", "<<=", ">>=",    "==", "!=", "<",  ">",   "<=", ">=", "&&", "||", "++", "--"};
    return arena.name("operator " + std::string(kTexts[static_cast<std::size_t>(op)]));
}

ClassDeclaration* class_of(const Type* type) {
    const auto* const c = as<ClassType>(type);
    return c != nullptr ? c->declaration : nullptr;
}

std::string text_of_class(const ClassDeclaration& c) {
    std::string out = c.name != nullptr ? *c.name : "<unnamed>";
    for (const Scope* s = c.scope; s != nullptr; s = s->outer()) {
        const Declaration* const owner = s->owner();
        const bool named = owner != nullptr && owner->name != nullptr &&
                           (owner->kind == DeclarationKind::Class || owner->kind == DeclarationKind::Namespace);
        if (named) out = *owner->name + "::" + out;
    }
    return out;
}

void add_function(Arena& arena, Scope& scope, Declaration* function) {
    Declaration* const known = scope.find(function->name);
    if (auto* const all = as<OverloadsDeclaration>(known)) {
        if (function->scope == nullptr) function->scope = &scope;
        all->functions.push_back(function);
        return;
    }
    if (known != nullptr && (known->kind == DeclarationKind::Function || known->kind == DeclarationKind::Template)) {
        auto* const all = arena.make<OverloadsDeclaration>();
        all->name = function->name;
        all->at = known->at;
        all->access = known->access;
        all->functions = {known, function};
        if (function->scope == nullptr) function->scope = &scope;
        scope.add(all);
        return;
    }
    scope.add(function);
}

std::vector<FunctionDeclaration*> functions_of(const Declaration* declaration) {
    std::vector<FunctionDeclaration*> out;
    if (const auto* const all = as<OverloadsDeclaration>(declaration)) {
        for (Declaration* d : all->functions)
            if (auto* const f = as<FunctionDeclaration>(d)) out.push_back(f);
    } else if (const auto* const f = as<FunctionDeclaration>(declaration)) {
        out.push_back(const_cast<FunctionDeclaration*>(f));
    }
    return out;
}

bool is_base(const ClassDeclaration& base, const ClassDeclaration& c) {
    return std::ranges::any_of(c.bases, [&](const BaseClass& b) {
        const ClassDeclaration* const one = class_of(b.type);
        return one != nullptr && (one == &base || is_base(base, *one));
    });
}

namespace {

// All ways to classes that have the name themselves, a virtual base's as one.
struct Hit {
    Declaration* declaration;
    const ClassDeclaration* in;
    const ClassDeclaration* part; // which of several bases of one class: the virtual one, or the way's first
    std::vector<const ClassDeclaration*> way;
};

void collect(const ClassDeclaration& c, Name name, std::vector<const ClassDeclaration*>& way, std::vector<Hit>& hits) {
    way.push_back(&c);
    Declaration* const own = c.members != nullptr ? c.members->find(name) : nullptr;
    if (own != nullptr) {
        hits.push_back({own, &c, nullptr, way});
    } else {
        for (const BaseClass& b : c.bases)
            if (const ClassDeclaration* const base = class_of(b.type)) collect(*base, name, way, hits);
    }
    way.pop_back();
}

// Whether the object c has one part only that is `base`.
int count_of(const ClassDeclaration& c, const ClassDeclaration& base) {
    if (!c.is_defined) return 1;
    int count = 0;
    for (const BasePart& p : parts_of(c)) count += p.type == &base ? 1 : 0;
    return count;
}

} // namespace

FoundMember find_member(const ClassDeclaration& c, Name name) {
    if (name == nullptr) return {};
    std::vector<Hit> hits;
    std::vector<const ClassDeclaration*> way;
    collect(c, name, way, hits);
    if (hits.empty()) return {};
    // One in a base of a class that has another one is hidden by it.
    std::vector<const Hit*> left;
    for (const Hit& h : hits)
        if (std::ranges::none_of(hits, [&](const Hit& other) { return is_base(*h.in, *other.in); })) left.push_back(&h);
    if (left.empty()) left.push_back(&hits.front());
    FoundMember out{left.front()->declaration, left.front()->in, false};
    for (const Hit* h : left) out.is_ambiguous |= h->in != out.in && h->declaration != out.declaration;
    // (a member that is no object's own is the same by every way)
    const bool of_object = std::ranges::any_of(functions_of(out.declaration),
                                               [](const FunctionDeclaration* f) { return !f->is_static_member; }) ||
                           out.declaration->kind == DeclarationKind::Field;
    if (of_object && left.size() > 1 && out.in != &c) out.is_ambiguous |= count_of(c, *out.in) > 1;
    return out;
}

WayToBase way_to_base(const ClassDeclaration& c, const ClassDeclaration& base) {
    WayToBase out;
    if (&c == &base) {
        out.path = {&c};
        return out;
    }
    // (the way with the most access, where a virtual base has several)
    for (const BaseClass& b : c.bases) {
        const ClassDeclaration* const one = class_of(b.type);
        if (one == nullptr) continue;
        WayToBase further = way_to_base(*one, base);
        if (further.path.empty()) continue;
        further.is_accessible &= b.access == Access::Public || b.access == Access::None;
        if (out.path.empty() || (!out.is_accessible && further.is_accessible)) {
            out.path = std::move(further.path);
            out.path.insert(out.path.begin(), &c);
            out.is_accessible = further.is_accessible;
        }
        out.is_ambiguous |= further.is_ambiguous;
    }
    out.is_ambiguous |= !out.path.empty() && count_of(c, base) > 1;
    return out;
}

// ---- the members nobody wrote

namespace {

const ClassDeclaration* element_class(QualifiedType type) {
    while (const auto* const array = as<ArrayType>(type.type)) type = array->element;
    return class_of(type);
}

// The classes a class is made of: its bases and the objects among its members.
template <class Visit> bool any_part(const ClassDeclaration& c, const Visit& visit) {
    for (const BaseClass& b : c.bases)
        if (const ClassDeclaration* const base = class_of(b.type); base != nullptr && visit(*base)) return true;
    for (const Declaration* d : c.in_order)
        if (const auto* const field = as<FieldDeclaration>(d))
            if (const ClassDeclaration* const part = element_class(field->type); part != nullptr && visit(*part))
                return true;
    return false;
}

bool has_tables(const ClassDeclaration& c) {
    return c.has_virtual_functions || !c.virtual_bases.empty();
}

std::vector<FunctionDeclaration*> members_named(const ClassDeclaration& c, std::string_view name) {
    if (c.members == nullptr) return {};
    for (const Declaration* d : c.members->all())
        if (d->name != nullptr && *d->name == name) return functions_of(c.members->find(d->name));
    return {};
}
std::vector<FunctionDeclaration*> constructors_of(const ClassDeclaration& c) {
    return members_named(c, "{constructor}");
}

const ClassDeclaration* referred_class(QualifiedType type) {
    const auto* const r = as<ReferenceType>(type.type);
    return r != nullptr ? class_of(r->to) : nullptr;
}

bool rest_has_values(const FunctionDeclaration& f, std::size_t from) {
    return f.parameters.size() <= from || f.parameters[from]->default_value != nullptr;
}

} // namespace

FunctionDeclaration* assignment_of(const ClassDeclaration& c) {
    for (FunctionDeclaration* f : members_named(c, "operator ="))
        if (f->parameters.size() == 1 && (referred_class(f->function_type()->parameters[0]) == &c ||
                                          class_of(f->function_type()->parameters[0]) == &c))
            return f;
    return nullptr;
}

namespace {

bool copies_need_const(const FunctionDeclaration* f) {
    if (f == nullptr) return true;
    const auto* const r = as<ReferenceType>(f->function_type()->parameters[0].type);
    return r == nullptr || r->to.qualifiers.is_const;
}

} // namespace

bool is_copy_constructor(const FunctionDeclaration& f) {
    if (f.special != SpecialMember::Constructor || f.of == nullptr) return false;
    const std::vector<QualifiedType>& p = f.function_type()->parameters;
    return !p.empty() && referred_class(p[0]) == f.of && rest_has_values(f, 1);
}

FunctionDeclaration* copy_constructor_of(const ClassDeclaration& c) {
    FunctionDeclaration* found = nullptr;
    for (FunctionDeclaration* f : constructors_of(c))
        if (is_copy_constructor(*f) && (found == nullptr || copies_need_const(f))) found = f;
    return found;
}

bool is_more_than_bytes(const ClassDeclaration& c) {
    const FunctionDeclaration* const copy = copy_constructor_of(c);
    return destructor_of(c) != nullptr || (copy != nullptr && !is_trivial(*copy));
}

bool is_trivial(const FunctionDeclaration& f) {
    if (!f.is_implicit || f.of == nullptr) return false;
    const ClassDeclaration& c = *f.of;
    if (f.special == SpecialMember::Destructor) return false; // (one is only declared when there is something to do)
    if (has_tables(c)) return false;
    if (is_copy_constructor(f))
        return !any_part(c, [](const ClassDeclaration& part) {
            const FunctionDeclaration* const copy = copy_constructor_of(part);
            return copy != nullptr && !is_trivial(*copy);
        });
    if (f.special == SpecialMember::Constructor)
        return !any_part(c, [](const ClassDeclaration& part) {
            bool is_missing = false;
            return default_constructor_of(part, is_missing) != nullptr || is_missing;
        });
    return !any_part(c, [](const ClassDeclaration& part) {
        const FunctionDeclaration* const assign = assignment_of(part);
        return assign != nullptr && !is_trivial(*assign);
    });
}

FunctionDeclaration* destructor_of(const ClassDeclaration& c) {
    const std::vector<FunctionDeclaration*> own = members_named(c, "{destructor}");
    return own.empty() ? nullptr : own.front();
}

FunctionDeclaration* default_constructor_of(const ClassDeclaration& c, bool& is_missing) {
    is_missing = false;
    const std::vector<FunctionDeclaration*> all = constructors_of(c);
    for (FunctionDeclaration* f : all)
        if (rest_has_values(*f, 0)) return is_trivial(*f) ? nullptr : f;
    is_missing = !all.empty();
    return nullptr;
}

namespace {
bool leads_to(const ClassDeclaration& c, const FieldDeclaration& f, std::vector<FieldDeclaration*>& way) {
    for (Declaration* const d : c.in_order) {
        auto* const one = as<FieldDeclaration>(d);
        if (one == nullptr || (one != &f && !one->is_unnamed_record)) continue;
        way.push_back(one);
        if (one == &f || leads_to(*class_of(one->type), f, way)) return true;
        way.pop_back();
    }
    return false;
}
} // namespace

std::vector<FieldDeclaration*> way_to_field(const ClassDeclaration& c, FieldDeclaration& f) {
    std::vector<FieldDeclaration*> way;
    if (f.of == &c || !leads_to(c, f, way)) way = {&f};
    return way;
}

bool is_plain(const ClassDeclaration& c) {
    if (has_tables(c) || !c.bases.empty() || destructor_of(c) != nullptr) return false;
    for (const FunctionDeclaration* f : constructors_of(c))
        if (!f->is_implicit) return false;
    for (const FunctionDeclaration* f : members_named(c, "operator ="))
        if (!f->is_implicit) return false;
    for (const Declaration* d : c.in_order) {
        const auto* const field = as<FieldDeclaration>(d);
        if (field == nullptr) continue;
        if (field->access == Access::Private || field->access == Access::Protected) return false;
        if (const ClassDeclaration* const part = element_class(field->type); part != nullptr && !is_plain(*part))
            return false;
    }
    return true;
}

void declare_missing_members(Unit& unit, ClassDeclaration& c) {
    const auto make = [&](Name name, SpecialMember special, Operator op, QualifiedType result,
                          std::vector<QualifiedType> parameters) {
        auto* const f = unit.arena.make<FunctionDeclaration>();
        f->name = name;
        f->at = c.at;
        f->of = &c;
        f->access = Access::Public;
        f->linkage = Linkage::Cpp;
        f->special = special;
        f->op = op;
        f->is_implicit = true;
        f->is_inline = true;
        FunctionType type;
        type.result = result;
        type.parameters = std::move(parameters);
        if (c.attributes.is_export && unit.target.is_16()) type.distance = Distance::Far;
        for (const QualifiedType& p : type.parameters) {
            auto* const parameter = unit.arena.make<ParameterDeclaration>();
            parameter->name = unit.arena.name("__that");
            parameter->at = c.at;
            parameter->type = parameter->written = p;
            parameter->is_local = parameter->is_defined = true;
            f->parameters.push_back(parameter);
        }
        f->type = unit.types.function(type);
        add_function(unit.arena, *c.members, f);
        return f;
    };
    const Type* const nothing = unit.types.basic(TypeKind::Void);
    const auto copied_from = [&](bool is_const) {
        Qualifiers q;
        q.is_const = is_const;
        return QualifiedType(unit.types.reference_to({c.type, q}));
    };
    const std::vector<FunctionDeclaration*> written = constructors_of(c);
    if (c.key != ClassKey::Union || !c.has_constructor) {
        if (std::ranges::none_of(written, [](const FunctionDeclaration* f) { return is_copy_constructor(*f); })) {
            const bool is_const = !any_part(
                c, [](const ClassDeclaration& part) { return !copies_need_const(copy_constructor_of(part)); });
            make(constructor_name(unit.arena), SpecialMember::Constructor, Operator::None, nothing,
                 {copied_from(is_const)});
        }
        if (written.empty())
            make(constructor_name(unit.arena), SpecialMember::Constructor, Operator::None, nothing, {});
    }
    if (assignment_of(c) == nullptr) {
        const bool is_const =
            !any_part(c, [](const ClassDeclaration& part) { return !copies_need_const(assignment_of(part)); });
        make(operator_name(unit.arena, Operator::Assign), SpecialMember::Operator, Operator::Assign,
             unit.types.reference_to(c.type), {copied_from(is_const)});
    }
    if (destructor_of(c) == nullptr &&
        any_part(c, [](const ClassDeclaration& part) { return destructor_of(part) != nullptr; })) {
        make(destructor_name(unit.arena), SpecialMember::Destructor, Operator::None, nothing, {});
    }
}

bool needs_first_values(const ClassDeclaration& c) {
    if (c.has_constructor) return false;
    const auto in_base = [](const BaseClass& b) { return needs_first_values(*class_of(b.type)); };
    if (std::ranges::any_of(c.bases, in_base)) return true;
    return std::ranges::any_of(c.in_order, [](const Declaration* d) {
        const auto* const field = as<FieldDeclaration>(d);
        if (field == nullptr || (field->name == nullptr && !field->is_unnamed_record)) return false;
        QualifiedType type = field->type;
        while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
        if (type->kind == TypeKind::Reference || type.qualifiers.is_const) return true;
        const ClassDeclaration* const part = class_of(type);
        return part != nullptr && needs_first_values(*part);
    });
}

} // namespace cb::build::front::cplusplus
