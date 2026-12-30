#include "build/front/types.hpp"

#include <algorithm>
#include <functional>

#include "build/front/declarations.hpp"
#include "build/front/tree.hpp"

namespace cb::build::front {
namespace {

bool is_unsigned_kind(TypeKind k) {
    switch (k) {
    case TypeKind::Bool: case TypeKind::UnsignedChar: case TypeKind::UnsignedShort: case TypeKind::UnsignedInt: case TypeKind::UnsignedLong: case TypeKind::UnsignedInt64: case TypeKind::Segment: return true;
    default: return false;
    }
}

// (as they are written, too)
bool is_one(QualifiedType a, QualifiedType b) { return a.type == b.type && a.qualifiers == b.qualifiers; }
bool are_one(const std::vector<QualifiedType>& a, const std::vector<QualifiedType>& b) { return std::ranges::equal(a, b, is_one); }

bool same(const FunctionType& a, const FunctionType& b) {
    return is_one(a.result, b.result) && are_one(a.parameters, b.parameters) && are_one(a.written, b.written) && a.has_prototype == b.has_prototype && a.variadic == b.variadic && a.convention == b.convention && a.distance == b.distance && a.is_interrupt == b.is_interrupt &&
           a.of_this == b.of_this && a.throws_listed == b.throws_listed && are_one(a.throws, b.throws) && a.rules == b.rules && a.record_as_in_c == b.record_as_in_c && a.last_on_stack == b.last_on_stack;
}

const char* name_of(TypeKind k) {
    switch (k) {
    case TypeKind::Error: return "<error>";
    case TypeKind::Void: return "void";
    case TypeKind::Bool: return "bool";
    case TypeKind::Char: return "char";
    case TypeKind::SignedChar: return "signed char";
    case TypeKind::UnsignedChar: return "unsigned char";
    case TypeKind::Short: return "short";
    case TypeKind::UnsignedShort: return "unsigned short";
    case TypeKind::Int: return "int";
    case TypeKind::UnsignedInt: return "unsigned int";
    case TypeKind::Long: return "long";
    case TypeKind::UnsignedLong: return "unsigned long";
    case TypeKind::Int64: return "__int64";
    case TypeKind::UnsignedInt64: return "unsigned __int64";
    case TypeKind::Float: return "float";
    case TypeKind::Double: return "double";
    case TypeKind::LongDouble: return "long double";
    case TypeKind::Segment: return "_segment";
    default: return "";
    }
}

const char* name_of(Distance d) { return d == Distance::Near ? "_near " : d == Distance::Far ? "_far " : d == Distance::Huge ? "_huge " : d == Distance::Near32 ? "__near32 " : ""; }

const char* name_of(Convention c) {
    switch (c) {
    case Convention::Cdecl: return "_cdecl ";
    case Convention::Stdcall: return "_stdcall ";
    case Convention::Pascal: return "_pascal ";
    case Convention::Fastcall: return "_fastcall ";
    default: return "";
    }
}

std::string before_name(const Qualifiers& q) {
    std::string out;
    if (q.is_const) out += "const ";
    if (q.is_volatile) out += "volatile ";
    if (q.is_unaligned) out += "__unaligned ";
    if (q.based != nullptr) {
        switch (q.based->kind) {
        case Based::Kind::Void: out += "_based(void) "; break;
        case Based::Kind::Self: out += "_based((_segment)_self) "; break;
        case Based::Kind::Segment: out += "_based(_segname(\"" + *q.based->segment + "\")) "; break;
        case Based::Kind::SegmentOf: case Based::Kind::Pointer: out += "_based(...) "; break;
        }
    }
    return out + name_of(q.distance);
}

std::string written(QualifiedType t, std::string inner);

// The arguments of a class made from a template, as Microsoft writes them: numbers of 32 bits with a sign, no const, no space before the last >.
std::string written(const std::vector<TemplateArgument*>& arguments) {
    std::string out;
    for (const TemplateArgument* a : arguments) {
        out += out.empty() ? "<" : ",";
        if (a->value == nullptr) {
            QualifiedType t = a->type;
            t.qualifiers.is_const = false;
            out += written(t, "");
        } else if (const auto* n = as<IntegerExpression>(a->value)) {
            out += std::to_string(static_cast<std::int32_t>(n->value));
        } else {
            const Expression* e = a->value;
            for (;;) {
                if (const auto* c = as<CastExpression>(e)) e = c->operand;
                else if (const auto* u = as<UnaryExpression>(e)) e = u->operand;
                else break;
            }
            const auto* const reference = as<ReferenceExpression>(e);
            const auto* const named = reference != nullptr ? as<ValueDeclaration>(reference->declaration) : nullptr;
            out += named != nullptr ? written(named->type, " " + *named->name) : "...";
        }
    }
    return out.empty() ? out : out + ">";
}

// `inner`: the declarator so far, what stands where the name is.
std::string written(QualifiedType t, std::string inner) {
    if (!t) return "<none>" + inner;
    const auto beside = [&](std::string name) { return inner.empty() ? name : name + " " + inner; };
    const auto pointer = [&](QualifiedType to, const std::string& mark) {
        // (the pointer's own const stands behind the star; the distance of what it points to before it)
        std::string own;
        if (t.qualifiers.is_const) own += "const ";
        if (t.qualifiers.is_volatile) own += "volatile ";
        own += name_of(t.qualifiers.distance);
        std::string declarator = mark + own + inner;
        while (!declarator.empty() && declarator.back() == ' ') declarator.pop_back();
        Qualifiers far = to.qualifiers;
        QualifiedType plain = to;
        if (to->is_function() || to->kind == TypeKind::Array) {
            std::string where;
            if (const auto* f = as<FunctionType>(to.type)) where = std::string(name_of(f->distance)) + name_of(f->convention);
            where += name_of(far.distance);
            plain.qualifiers.distance = Distance::Default;
            return written(plain, "(" + where + declarator + ")");
        }
        plain.qualifiers.distance = Distance::Default;
        plain.qualifiers.based = nullptr;
        far.is_const = far.is_volatile = far.is_unaligned = false;
        return written(plain, before_name(far) + declarator);
    };
    switch (t->kind) {
    case TypeKind::Pointer: return pointer(static_cast<const PointerType*>(t.type)->to, "*");
    case TypeKind::Reference: return pointer(static_cast<const ReferenceType*>(t.type)->to, "&");
    case TypeKind::MemberPointer: {
        const auto* m = static_cast<const MemberPointerType*>(t.type);
        return pointer(m->to, written(m->of, "") + "::*");
    }
    case TypeKind::Array: {
        const auto* a = static_cast<const ArrayType*>(t.type);
        QualifiedType element = a->element;
        element.qualifiers.is_const |= t.qualifiers.is_const;
        element.qualifiers.is_volatile |= t.qualifiers.is_volatile;
        return written(element, inner + "[" + (a->count ? std::to_string(*a->count) : "") + "]");
    }
    case TypeKind::Function: {
        const auto* f = static_cast<const FunctionType*>(t.type);
        std::string list;
        for (const QualifiedType& p : f->parameters) list += (list.empty() ? "" : ", ") + written(p, "");
        if (f->variadic) list += list.empty() ? "..." : ", ...";
        if (list.empty() && f->has_prototype) list = "void";
        std::string after = f->of_this.is_const ? " const" : "";
        if (f->of_this.is_volatile) after += " volatile";
        const bool in_parentheses = !inner.empty() && inner.front() == '(';
        const std::string how = in_parentheses ? "" : std::string(name_of(f->distance)) + name_of(f->convention);
        return written(f->result, how + inner + "(" + list + ")" + after);
    }
    case TypeKind::Class: {
        const ClassDeclaration& d = *static_cast<const ClassType*>(t.type)->declaration;
        const char* const key = d.key == ClassKey::Struct ? "struct " : d.key == ClassKey::Union ? "union " : "class ";
        return beside(before_name(t.qualifiers) + key + (d.name != nullptr ? *d.name : "<unnamed>") + written(d.template_arguments));
    }
    case TypeKind::Enum: {
        const EnumDeclaration& d = *static_cast<const EnumType*>(t.type)->declaration;
        return beside(before_name(t.qualifiers) + "enum " + (d.name != nullptr ? *d.name : "<unnamed>"));
    }
    case TypeKind::TemplateParameter: {
        const auto* d = static_cast<const TemplateParameterType*>(t.type)->declaration;
        return beside(before_name(t.qualifiers) + (d->name != nullptr ? *d->name : "<unnamed>"));
    }
    case TypeKind::Dependent: {
        const auto* d = static_cast<const DependentType*>(t.type);
        std::string name = d->scope != nullptr ? written(d->scope, "") + "::" : "";
        name += d->of != nullptr && d->of->name != nullptr ? *d->of->name : d->name != nullptr ? *d->name : "";
        if (d->of != nullptr) name += "<...>";
        return beside(before_name(t.qualifiers) + name);
    }
    default: return beside(before_name(t.qualifiers) + name_of(t->kind));
    }
}

}  // namespace

bool operator<(const Based& a, const Based& b) {
    if (a.kind != b.kind) return a.kind < b.kind;
    if (a.segment != b.segment) return std::less<>()(a.segment, b.segment);
    return std::less<>()(a.expression, b.expression);
}

bool Type::is_dependent() const {
    switch (kind) {
    case TypeKind::TemplateParameter: case TypeKind::Dependent: return true;
    case TypeKind::Pointer: return static_cast<const PointerType*>(this)->to->is_dependent();
    case TypeKind::Reference: return static_cast<const ReferenceType*>(this)->to->is_dependent();
    case TypeKind::MemberPointer: {
        const auto* m = static_cast<const MemberPointerType*>(this);
        return m->of->is_dependent() || m->to->is_dependent();
    }
    case TypeKind::Array: {
        const auto* a = static_cast<const ArrayType*>(this);
        return a->bound != nullptr || a->element->is_dependent();
    }
    case TypeKind::Function: {
        const auto* f = static_cast<const FunctionType*>(this);
        return f->result->is_dependent() || std::ranges::any_of(f->parameters, [](const QualifiedType& p) { return p->is_dependent(); });
    }
    default: return false;
    }
}

TypeTable::TypeTable(Arena& arena, const Target& target) : arena_(arena), target_(target) {
    for (int k = 0; k <= static_cast<int>(TypeKind::Segment); ++k) basic_.push_back(arena_.make<Type>(static_cast<TypeKind>(k)));
}

const Type* TypeTable::basic(TypeKind kind) const { return basic_[static_cast<std::size_t>(kind)]; }

TypeTable::QualifiedKey TypeTable::key(QualifiedType t) const {
    const Qualifiers& q = t.qualifiers;
    std::uint64_t bits = (q.is_const ? 1u : 0u) | (q.is_volatile ? 2u : 0u) | (q.is_unaligned ? 4u : 0u) | static_cast<std::uint64_t>(q.distance) << 3;
    if (q.based != nullptr) bits |= static_cast<std::uint64_t>(based_number_.at(q.based)) << 8;
    return {t.type, bits};
}

// (an array and a function among the parameters are what they become)
bool take_the_same(const FunctionType& a, const FunctionType& b) {
    const auto is_own = [](QualifiedType x, QualifiedType y) {
        const auto becomes_another = [](QualifiedType t) { return t->kind == TypeKind::Array || t->is_function(); };
        return becomes_another(x) || becomes_another(y) || (x.qualifiers.is_const == y.qualifiers.is_const && x.qualifiers.is_volatile == y.qualifiers.is_volatile);
    };
    return std::ranges::equal(a.written.empty() ? a.parameters : a.written, b.written.empty() ? b.parameters : b.written, is_own) &&
           std::ranges::equal(a.parameters, b.parameters, [](QualifiedType x, QualifiedType y) { return are_written_the_same(x.type, y.type); });
}

bool are_written_the_same(const Type* a, const Type* b) {
    if (a == b || a->kind != b->kind) return true;
    const auto inside = [&]<class T>(QualifiedType T::* what) {
        return are_written_the_same((static_cast<const T*>(a)->*what).type, (static_cast<const T*>(b)->*what).type);
    };
    switch (a->kind) {
    case TypeKind::Pointer: return inside(&PointerType::to);
    case TypeKind::Reference: return inside(&ReferenceType::to);
    case TypeKind::MemberPointer: return inside(&MemberPointerType::to);
    case TypeKind::Array: return inside(&ArrayType::element);
    case TypeKind::Function: return inside(&FunctionType::result) && take_the_same(static_cast<const FunctionType&>(*a), static_cast<const FunctionType&>(*b));
    default: return true;
    }
}

namespace {

QualifiedType itself(QualifiedType t) { return {t.type->itself(), t.qualifiers}; }

// What leads to an object of `class _far C` is far when nothing else is written.
QualifiedType as_led_to(QualifiedType to) {
    if (const auto* c = as<ClassType>(to.type); c != nullptr && to.qualifiers.distance == Distance::Default) to.qualifiers.distance = c->declaration->distance;
    return to;
}

}  // namespace

const PointerType* TypeTable::pointer_to(QualifiedType to) {
    to = as_led_to(to);
    const PointerType*& known = pointers_[key(to)];
    if (known != nullptr) return known;
    auto* const made = arena_.make<PointerType>(to);
    known = made;
    if (to->plain != nullptr) made->plain = pointer_to(itself(to));
    return made;
}
const ReferenceType* TypeTable::reference_to(QualifiedType to) {
    to = as_led_to(to);
    const ReferenceType*& known = references_[key(to)];
    if (known != nullptr) return known;
    auto* const made = arena_.make<ReferenceType>(to);
    known = made;
    if (to->plain != nullptr) made->plain = reference_to(itself(to));
    return made;
}
// The first pointer to a member of a class fixes how all of them are made; a pragma after it changes nothing.
void TypeTable::settle(ClassDeclaration& c) const {
    if (c.inheritance_is_fixed) return;
    if (member_form_ == MemberPointers::OfClass) {
        c.inheritance_is_fixed = c.is_being_defined || c.is_defined;
        return;
    }
    c.inheritance = member_form_ == MemberPointers::Single ? Inheritance::Single : member_form_ == MemberPointers::Multiple ? Inheritance::Multiple : Inheritance::Unspecified;
    c.inheritance_is_fixed = c.inheritance_is_said = true;
    settled_.push_back(&c);
}
const MemberPointerType* TypeTable::member_pointer(const Type* of, QualifiedType to) {
    // (Visual C++ 4.0 waits until it asks for the size of one)
    if (const auto* c = as<ClassType>(of); c != nullptr && target_.version < 1000) settle(*c->declaration);
    const MemberPointerType*& known = member_pointers_[{of, key(to)}];
    if (known != nullptr) return known;
    auto* const made = arena_.make<MemberPointerType>(of, to);
    known = made;
    if (to->plain != nullptr) made->plain = member_pointer(of, itself(to));
    return made;
}
const ArrayType* TypeTable::array_of(QualifiedType element, std::optional<std::uint32_t> count, const Expression* bound) {
    if (bound != nullptr) return arena_.make<ArrayType>(element, count, bound);     // (each is its own)
    const ArrayType*& known = arrays_[{key(element), count ? static_cast<std::int64_t>(*count) : -1}];
    if (known != nullptr) return known;
    auto* const made = arena_.make<ArrayType>(element, count);
    known = made;
    if (element->plain != nullptr) made->plain = array_of(itself(element), count);
    return made;
}
const FunctionType* TypeTable::function(const FunctionType& like) {
    if (!like.written.empty() && are_one(like.written, like.parameters)) {      // (nothing is written that the type does not say)
        FunctionType shorter = like;
        shorter.written.clear();
        return function(shorter);
    }
    const auto [first, last] = functions_.equal_range(like.result.type);
    for (auto it = first; it != last; ++it)
        if (same(*it->second, like)) return it->second;
    auto* const made = arena_.make<FunctionType>(like);
    made->plain = nullptr;
    functions_.emplace(like.result.type, made);
    const auto has_plain = [](QualifiedType t) { return t->plain != nullptr; };
    if (has_plain(like.result) || !like.written.empty() || std::ranges::any_of(like.parameters, has_plain) || std::ranges::any_of(like.throws, has_plain)) {
        FunctionType plain = like;
        plain.result = itself(like.result);
        plain.written.clear();
        std::ranges::transform(like.parameters, plain.parameters.begin(), itself);
        std::ranges::transform(like.throws, plain.throws.begin(), itself);
        made->plain = function(plain);
    }
    return made;
}
const ClassType* TypeTable::class_type(ClassDeclaration* declaration) {
    const Type*& known = by_declaration_[declaration];
    if (known == nullptr) known = arena_.make<ClassType>(declaration);
    return static_cast<const ClassType*>(known);
}
const EnumType* TypeTable::enum_type(EnumDeclaration* declaration) {
    const Type*& known = by_declaration_[declaration];
    if (known == nullptr) known = arena_.make<EnumType>(declaration);
    return static_cast<const EnumType*>(known);
}
const TemplateParameterType* TypeTable::template_parameter(const TemplateParameterDeclaration* declaration) {
    const Type*& known = by_declaration_[declaration];
    if (known == nullptr) known = arena_.make<TemplateParameterType>(declaration);
    return static_cast<const TemplateParameterType*>(known);
}
const DependentType* TypeTable::dependent(const DependentType& like) {
    for (const DependentType* d : dependents_)
        if (d->scope == like.scope && d->name == like.name && d->of == like.of && d->arguments == like.arguments) return d;
    dependents_.push_back(arena_.make<DependentType>(like));
    return dependents_.back();
}
const Based* TypeTable::based(const Based& like) {
    const Based*& known = based_[like];
    if (known == nullptr) {
        known = arena_.make<Based>(like);
        based_number_.emplace(known, static_cast<std::uint32_t>(based_number_.size() + 1));
    }
    return known;
}

Layout TypeTable::layout_of(QualifiedType t) const {
    const auto number = [](int size) { return Layout{static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size)}; };
    switch (t->kind) {
    case TypeKind::Error: case TypeKind::Void: case TypeKind::Function: case TypeKind::TemplateParameter: case TypeKind::Dependent: return {};
    case TypeKind::Bool: case TypeKind::Char: case TypeKind::SignedChar: case TypeKind::UnsignedChar: return number(1);
    case TypeKind::Short: case TypeKind::UnsignedShort: case TypeKind::Segment: return number(2);
    case TypeKind::Int: case TypeKind::UnsignedInt: return number(target_.int_size());
    case TypeKind::Enum: {
        const auto* e = static_cast<const EnumType*>(t.type)->declaration;
        return e->number != nullptr ? layout_of(e->number) : number(target_.int_size());
    }
    case TypeKind::Long: case TypeKind::UnsignedLong: case TypeKind::Float: return number(4);
    case TypeKind::Int64: case TypeKind::UnsignedInt64: case TypeKind::Double: return number(8);
    case TypeKind::LongDouble: return target_.is_16() ? Layout{10, 2} : number(8);      // (Visual C++ for 32 bits has no other than double)
    case TypeKind::Pointer: case TypeKind::Reference: {
        const QualifiedType to = t->kind == TypeKind::Pointer ? static_cast<const PointerType*>(t.type)->to : static_cast<const ReferenceType*>(t.type)->to;
        if (to.qualifiers.based != nullptr) return number(target_.int_size());      // (an offset alone)
        if (const auto* f = as<FunctionType>(to.type)) return number(target_.pointer_size(target_.of_code(f->distance != Distance::Default ? f->distance : to.qualifiers.distance)));
        return number(target_.pointer_size(target_.of_data(to.qualifiers.distance)));
    }
    case TypeKind::MemberPointer: {
        const auto* m = static_cast<const MemberPointerType*>(t.type);
        const auto* c = as<ClassType>(m->of);
        if (c != nullptr) settle(*c->declaration);
        const Inheritance how = c != nullptr ? c->declaration->inheritance : Inheritance::Unspecified;
        // The words beside the address of a function; a member's offset is a word itself, and the first of those takes no more.
        const int more = how == Inheritance::Single ? 0 : how == Inheritance::Multiple ? 1 : how == Inheritance::Virtual ? 2 : 3;
        const int first = m->to->is_function() ? target_.code_pointer_size() : target_.int_size();
        const int beside = m->to->is_function() ? more : std::max(more - 1, 0);
        const int size = first + beside * target_.int_size();
        return {static_cast<std::uint32_t>(size), target_.is_16() ? 1u : size > 4 ? 8u : 4u};
    }
    case TypeKind::Array: {
        const auto* a = static_cast<const ArrayType*>(t.type);
        const Layout one = layout_of(a->element);
        return {one.size * a->count.value_or(0), one.alignment};
    }
    case TypeKind::Class: return static_cast<const ClassType*>(t.type)->declaration->layout;
    }
    return {};
}

bool TypeTable::is_unsigned(const Type* t) const {
    if (t->kind == TypeKind::Char) return target_.char_is_unsigned;
    if (const auto* e = as<EnumType>(t)) return e->declaration->number != nullptr && is_unsigned(e->declaration->number);
    return is_unsigned_kind(t->kind);
}

const Type* TypeTable::difference_type(QualifiedType to) const {
    const Distance d = target_.of_data(to.qualifiers.distance);
    return basic(target_.is_16() && (d == Distance::Huge || d == Distance::Near32) ? TypeKind::Long : TypeKind::Int);
}

const Type* TypeTable::promoted(const Type* t) const {
    switch (t->kind) {
    case TypeKind::Bool: case TypeKind::Char: case TypeKind::SignedChar: case TypeKind::UnsignedChar: case TypeKind::Short: return basic(TypeKind::Int);
    case TypeKind::UnsignedShort: case TypeKind::Segment: return basic(target_.is_16() ? TypeKind::UnsignedInt : TypeKind::Int);
    case TypeKind::Enum: {
        const Type* const number = static_cast<const EnumType*>(t)->declaration->number;
        return number != nullptr ? promoted(number) : basic(TypeKind::Int);
    }
    default: return t;
    }
}

const Type* TypeTable::common(const Type* a, const Type* b) const {
    for (const TypeKind k : {TypeKind::LongDouble, TypeKind::Double, TypeKind::Float})
        if (a->kind == k || b->kind == k) return basic(k);
    a = promoted(a);
    b = promoted(b);
    if (a->kind == b->kind) return a;
    for (const TypeKind k : {TypeKind::UnsignedInt64, TypeKind::Int64, TypeKind::UnsignedLong})
        if (a->kind == k || b->kind == k) return basic(k);
    if (a->kind == TypeKind::Long || b->kind == TypeKind::Long) {
        const bool with_unsigned = a->kind == TypeKind::UnsignedInt || b->kind == TypeKind::UnsignedInt;
        return basic(with_unsigned && !target_.is_16() ? TypeKind::UnsignedLong : TypeKind::Long);     // (a long of 32 bits holds an unsigned int of 16)
    }
    return basic(TypeKind::UnsignedInt);
}

std::string text_of(QualifiedType t, std::string_view name) { return written(t, std::string(name)); }

}  // namespace cb::build::front
