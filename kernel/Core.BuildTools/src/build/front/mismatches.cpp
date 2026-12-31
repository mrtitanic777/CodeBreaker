#include "build/front/mismatches.hpp"

#include <algorithm>
#include <format>

#include "build/front/expressions.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front {
namespace {

QualifiedType pointed_to(QualifiedType t) { return static_cast<const PointerType*>(t.type)->to; }

std::string_view word_of(Convention c) {
    switch (c) {
    case Convention::Stdcall: return "__stdcall ";
    case Convention::Pascal: return "__pascal ";
    case Convention::Fastcall: return "__fastcall ";
    default: return "__cdecl ";
    }
}

std::string_view word_of(Distance d) {
    switch (d) {
    case Distance::Far: return "__far ";
    case Distance::Huge: return "__huge ";
    default: return "__near ";
    }
}

std::string qualifiers_of(const Qualifiers& q) { return std::string(q.is_const ? "const " : "") + (q.is_volatile ? "volatile " : ""); }

std::string written(const Unit& unit, QualifiedType t, const std::string& inner) {
    switch (t->kind) {
    case TypeKind::Pointer: {
        const QualifiedType to = pointed_to(t);
        // (a pointer to a pointer has a space behind it, where nothing else stands there)
        std::string star = "*" + qualifiers_of(t.qualifiers) + (inner.empty() && to->is_pointer() ? " " : "") + inner;
        if (const auto* const f = as<FunctionType>(to.type)) {
            const Distance d = f->distance != Distance::Default ? f->distance : to.qualifiers.distance;
            star.insert(0, word_of(f->convention == Convention::Default ? unit.target.convention : f->convention));
            if (unit.target.is_16()) star.insert(0, word_of(unit.target.of_code(d)));
            return written(unit, to, "(" + star + ")");
        }
        if (unit.target.is_16()) star.insert(0, word_of(unit.target.of_data(to.qualifiers.distance)));
        return written(unit, to, to->kind == TypeKind::Array ? "(" + star + ")" : star);
    }
    case TypeKind::Array: {
        const auto* const a = static_cast<const ArrayType*>(t.type);
        QualifiedType element = a->element;
        element.qualifiers.is_const |= t.qualifiers.is_const;
        element.qualifiers.is_volatile |= t.qualifiers.is_volatile;
        return written(unit, element, inner + "[" + (a->count ? std::to_string(*a->count) : "") + "]");
    }
    case TypeKind::Function: {
        const auto* const f = static_cast<const FunctionType*>(t.type);
        std::string list;
        for (const QualifiedType& p : f->parameters) list += (list.empty() ? "" : ",") + written(unit, p, "");
        if (f->variadic) list += list.empty() ? "..." : ",...";
        if (list.empty()) list = f->has_prototype ? "void " : "void";
        return written(unit, f->result, inner + "(" + list + ")");
    }
    // (an enum is an int, and a char with a sign one without a word for it)
    case TypeKind::Enum: return qualifiers_of(t.qualifiers) + "int " + inner;
    case TypeKind::SignedChar: return qualifiers_of(t.qualifiers) + "char " + inner;
    default: {
        QualifiedType plain = t;
        plain.qualifiers = {};
        return qualifiers_of(t.qualifiers) + text_of(plain) + " " + inner;
    }
    }
}

bool is_number(const Type* t) { return t->is_arithmetic(); }

}  // namespace

std::string text_of_c(const Unit& unit, QualifiedType type) { return written(unit, type, ""); }

QualifiedType shown_type(const Unit& unit, const Expression* e) {
    const auto* const c = as<CastExpression>(e);
    if (c != nullptr && c->cast == CastKind::ArrayToPointer && as<TextExpression>(c->operand) != nullptr) return c->operand->type;
    if (c != nullptr && c->cast == CastKind::LvalueToValue) return c->operand->type;
    return is_number(e->type.type) ? named_type(unit.types, e) : e->type;
}

Mismatches::Found Mismatches::look_at_functions(const FunctionType& to, const FunctionType& from, Seen& seen, Position at) const {
    const auto how = [&](const FunctionType& f) { return f.convention == Convention::Default ? unit_.target.convention : f.convention; };
    if (how(to) != how(from) || unit_.target.of_code(to.distance) != unit_.target.of_code(from.distance)) seen.other_attributes = true;
    Diagnostics& say = unit_.diagnostics;
    const auto differ = [&] {
        if (unit_.target.is_16()) return say.warning(at, 4113, 1, "function parameter lists differed");
        const auto text = [&](const FunctionType& f) { return written(unit_, QualifiedType(&f), "(" + std::string(word_of(how(f))) + "*)"); };
        say.warning(at, 4113, 1, std::format("'{}' differs in parameter lists from '{}'", text(from), text(to)));
    };
    const auto fits_rest = [&] { say.warning(at, 4220, 4, "varargs matches remaining parameters"); };
    if (!to.has_prototype) {
        if (from.variadic) fits_rest();
    } else if (!from.has_prototype) {
        differ();
    } else {
        // (nothing between the parentheses is one parameter, of the type void)
        const auto list = [](const FunctionType& f) {
            std::vector<const Type*> types;
            for (const QualifiedType& p : f.parameters) types.push_back(p.type);
            if (types.empty() && !f.variadic) types.push_back(nullptr);
            return types;
        };
        const auto a = list(to), b = list(from);
        const bool rest_fits = (to.variadic && b.size() >= a.size()) || (from.variadic && a.size() >= b.size());
        if (a.size() != b.size() && !rest_fits) {
            differ();
        } else {
            const std::size_t known = std::min(a.size(), b.size());
            const Expressions rules(unit_);
            bool differs_in_sign = false;
            for (std::size_t i = 0; i < known; ++i) {
                if (a[i] == b[i] || (a[i] != nullptr && b[i] != nullptr && rules.same(a[i], b[i], false))) continue;
                const bool is_sign = a[i] != nullptr && b[i] != nullptr && a[i]->is_integer() && b[i]->is_integer() && unit_.types.is_unsigned(a[i]) != unit_.types.is_unsigned(b[i]) &&
                                     number_rank(a[i]) == number_rank(b[i]);
                if (is_sign) {
                    differs_in_sign = true;
                    continue;
                }
                seen.other_parameters = true;
                say.warning(at, 4028, 1, std::format("formal parameter {} different from declaration", i + 1));
            }
            // (2.0 takes the word of the rest for a sign too)
            if (a.size() != b.size() || ((differs_in_sign || to.variadic != from.variadic) && unit_.target.version == 900)) fits_rest();
        }
    }
    return look(to.result, from.result, false, seen, at);
}

Mismatches::Found Mismatches::look(QualifiedType to, QualifiedType from, bool is_first, Seen& seen, Position at) const {
    seen.drops_const |= from.qualifiers.is_const && !to.qualifiers.is_const;
    seen.drops_volatile |= from.qualifiers.is_volatile && !to.qualifiers.is_volatile;
    if (are_same(to.type, from.type)) return Found::Same;
    if (const auto *const a = as<PointerType>(to.type), *const b = as<PointerType>(from.type); a != nullptr && b != nullptr) {
        const Found inside = look(a->to, b->to, false, seen, at);
        const Target& t = unit_.target;
        const bool same_way = a->to->is_function() || (t.of_data(a->to.qualifiers.distance) == t.of_data(b->to.qualifiers.distance) && a->to.qualifiers.based == b->to.qualifiers.based);
        return inside == Found::Same && !same_way ? Found::Types : inside;
    }
    if (const auto *const a = as<ArrayType>(to.type), *const b = as<ArrayType>(from.type); a != nullptr && b != nullptr) {
        const Found inside = look(a->element, b->element, false, seen, at);
        return inside == Found::Same && a->count != b->count ? Found::Subscripts : inside;
    }
    if (const auto *const a = as<FunctionType>(to.type), *const b = as<FunctionType>(from.type); a != nullptr && b != nullptr) return look_at_functions(*a, *b, seen, at);
    const auto leads_on = [](const Type* t) { return t->is_pointer() || t->is_function() || t->kind == TypeKind::Array; };
    if (leads_on(to.type) || leads_on(from.type)) return Found::Levels;
    if (is_first && (to->is_void() || from->is_void())) return Found::Same;
    if (to->is_integer() && from->is_integer() && unit_.types.size_of(to) == unit_.types.size_of(from)) {
        const auto number = [&](const Type* t) { return as<EnumType>(t) != nullptr ? TypeKind::Int : t->kind == TypeKind::SignedChar && !unit_.target.char_is_unsigned ? TypeKind::Char : t->kind; };
        return number(to.type) == number(from.type) ? Found::Same : Found::Slight;
    }
    return Found::Types;
}

void Mismatches::of_levels(QualifiedType to, QualifiedType from, std::string_view place, Position at) const { say(Found::Levels, to, from, place, at); }

void Mismatches::say(Found found, QualifiedType to, QualifiedType from, std::string_view place, Position at) const {
    Diagnostics& d = unit_.diagnostics;
    const bool is_16 = unit_.target.is_16();
    const auto a = [&] { return text_of_c(unit_, to); };
    const auto b = [&] { return text_of_c(unit_, from); };
    switch (found) {
    case Found::Same: return;
    case Found::Slight:
        return d.warning(at, 4057, 4, is_16 ? std::format("'{}' : indirection to slightly different base types", place) : std::format("'{}' : '{}' differs in indirection to slightly different base types from '{}'", place, a(), b()));
    case Found::Subscripts: return d.warning(at, 4048, 1, is_16 ? "different declared array subscripts" : std::format("different array subscripts : '{}' and '{}'", a(), b()));
    case Found::Levels: return d.warning(at, 4047, 1, is_16 ? std::format("'{}' : different levels of indirection", place) : std::format("'{}' : '{}' differs in levels of indirection from '{}'", place, a(), b()));
    case Found::Types:
        if (is_16) return d.warning(at, 4049, 1, std::format("'{}' : indirection to different types", place));
        return d.warning(at, 4133, 1, std::format("'{}' : incompatible types - from '{}' to '{}'", place, b(), a()));
    }
}

Mismatches::Added Mismatches::of_pointers(QualifiedType to, QualifiedType from, std::string_view place, Position at, Use use) const {
    const auto lead = [](QualifiedType t) {     // (a text is shown as the array it is)
        const auto* const a = as<ArrayType>(t.type);
        return a != nullptr ? a->element : pointed_to(t);
    };
    const QualifiedType x = lead(to), y = lead(from);
    Diagnostics& d = unit_.diagnostics;
    const bool is_16 = unit_.target.is_16();
    if ((x->is_void() || y->is_void()) && x.type != y.type) {
        if (use == Use::Ordered) d.warning(at, 4133, 1, is_16 ? std::format("'{}' : incompatible types - pointer to 'void' combined with pointer to type", place) : std::format("'{}' : incompatible types - from '{}' to '{}'", place, text_of_c(unit_, from), text_of_c(unit_, to)));
        if (use != Use::Converted) return Added::Nothing;
        if (x->is_function() || y->is_function()) {
            d.warning(at, 4152, 4, "nonstandard extension, function/data pointer conversion in expression");
            return Added::Nothing;
        }
    }
    Seen seen;
    const bool any = x->is_void() || y->is_void();
    if (any) {
        seen.drops_const = y.qualifiers.is_const && !x.qualifiers.is_const;
        seen.drops_volatile = y.qualifiers.is_volatile && !x.qualifiers.is_volatile;
    }
    const Found found = any ? Found::Same : look(x, y, true, seen, at);
    if (seen.other_attributes) {
        const std::string text = std::format("'{}' : pointers to functions with different attributes", place);
        if (unit_.target.is_rebuild) d.warning(at, 2152, 1, text);      // (decompiled C does not say what a pointer's function is called with)
        else d.error(at, 2152, text);
        return Added::Nothing;
    }
    if (use == Use::Converted && (seen.drops_const || seen.drops_volatile)) {
        if (is_16) {
            d.warning(at, 4090, 1, std::format("'{}' : different const or volatile qualifiers", place));
        } else {
            if (seen.drops_volatile) d.warning(at, 4090, 1, std::format("'{}' : different 'volatile' qualifiers", place));
            if (seen.drops_const) d.warning(at, 4090, 1, std::format("'{}' : different 'const' qualifiers", place));
        }
        return x->is_void() ? Added::PointerMismatch : Added::DifferentTypes;
    }
    say(found, to, from, place, at);
    return found == Found::Levels || found == Found::Subscripts || (found == Found::Same && seen.other_parameters) ? Added::DifferentTypes : Added::Nothing;
}

}  // namespace cb::build::front
