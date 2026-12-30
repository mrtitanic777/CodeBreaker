// The names the object file has for what is declared (see linker_names.hpp).
#include "build/front/cplusplus/linker_names.hpp"

#include <algorithm>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/placing.hpp"
#include "build/front/tree.hpp"

namespace cb::build::front::cplusplus {

using namespace decorated;

namespace {

constexpr const char* kUnnamed = "__unnamed";

decorated::Qualifiers qualifiers_of(const front::Qualifiers& q) {
    return {.constant = q.is_const, .changing = q.is_volatile};
}

decorated::Access access_of(front::Access access) {
    switch (access) {
    case front::Access::Private: return decorated::Access::Private;
    case front::Access::Protected: return decorated::Access::Protected;
    case front::Access::None:
    case front::Access::Public: break;
    }
    return decorated::Access::Public;
}

Tag tag_of(ClassKey key) {
    return key == ClassKey::Union ? Tag::Union : key == ClassKey::Class ? Tag::Class : Tag::Struct;
}

Basic basic_of(TypeKind kind) {
    switch (kind) {
    case TypeKind::Bool: return Basic::Bool;
    case TypeKind::Char: return Basic::Char;
    case TypeKind::SignedChar: return Basic::SignedChar;
    case TypeKind::UnsignedChar: return Basic::UnsignedChar;
    case TypeKind::Short: return Basic::Short;
    case TypeKind::UnsignedShort: return Basic::UnsignedShort;
    case TypeKind::Int: return Basic::Int;
    case TypeKind::UnsignedInt: return Basic::UnsignedInt;
    case TypeKind::Long: return Basic::Long;
    case TypeKind::UnsignedLong: return Basic::UnsignedLong;
    case TypeKind::Int64: return Basic::Int64;
    case TypeKind::UnsignedInt64: return Basic::UnsignedInt64;
    case TypeKind::Float: return Basic::Float;
    case TypeKind::Double: return Basic::Double;
    case TypeKind::LongDouble: return Basic::LongDouble;
    case TypeKind::Segment: return Basic::Segment;
    default: return Basic::Void;
    }
}

Special special_of(const FunctionDeclaration& f) {
    switch (f.special) {
    case SpecialMember::Constructor: return Special::Constructor;
    case SpecialMember::Destructor: return Special::Destructor;
    case SpecialMember::Conversion: return Special::Conversion;
    case SpecialMember::None:
    case SpecialMember::Operator: break;
    }
    switch (f.op) {
    case Operator::None: return Special::None;
    case Operator::New: return Special::New;
    case Operator::Delete: return Special::Delete;
    case Operator::Call: return Special::Call;
    case Operator::Index: return Special::Index;
    case Operator::Arrow: return Special::Arrow;
    case Operator::ArrowStar: return Special::ArrowStar;
    case Operator::Comma: return Special::Comma;
    case Operator::Plus: return Special::Plus;
    case Operator::Minus: return Special::Minus;
    case Operator::Star: return Special::Star;
    case Operator::Slash: return Special::Divide;
    case Operator::Percent: return Special::Remainder;
    case Operator::Caret: return Special::Xor;
    case Operator::Ampersand: return Special::Ampersand;
    case Operator::Pipe: return Special::Or;
    case Operator::Tilde: return Special::Complement;
    case Operator::Not: return Special::Not;
    case Operator::ShiftLeft: return Special::ShiftLeft;
    case Operator::ShiftRight: return Special::ShiftRight;
    case Operator::Assign: return Special::Assign;
    case Operator::PlusAssign: return Special::PlusAssign;
    case Operator::MinusAssign: return Special::MinusAssign;
    case Operator::StarAssign: return Special::StarAssign;
    case Operator::SlashAssign: return Special::DivideAssign;
    case Operator::PercentAssign: return Special::RemainderAssign;
    case Operator::CaretAssign: return Special::XorAssign;
    case Operator::AmpersandAssign: return Special::AndAssign;
    case Operator::PipeAssign: return Special::OrAssign;
    case Operator::ShiftLeftAssign: return Special::ShiftLeftAssign;
    case Operator::ShiftRightAssign: return Special::ShiftRightAssign;
    case Operator::Equal: return Special::Equal;
    case Operator::NotEqual: return Special::Unequal;
    case Operator::Less: return Special::Less;
    case Operator::Greater: return Special::Greater;
    case Operator::LessEqual: return Special::LessEqual;
    case Operator::GreaterEqual: return Special::GreaterEqual;
    case Operator::AndAnd: return Special::AndAnd;
    case Operator::OrOr: return Special::OrOr;
    case Operator::Increment: return Special::Increment;
    case Operator::Decrement: return Special::Decrement;
    }
    return Special::None;
}

bool has_c_name(const FunctionDeclaration& f) {
    return f.of == nullptr && f.linkage == Linkage::C;
}

Reach reach_of(Distance distance) {
    return distance == Distance::Huge ? Reach::Huge : distance == Distance::Far ? Reach::Far : Reach::Near;
}

std::string text_of_name(front::Name name) {
    return name != nullptr ? *name : std::string();
}

// The variable at the bottom of `p`, `(_segment)p` or `&x`.
const Declaration* named_in(const Expression* e) {
    while (e != nullptr) {
        if (const auto* const reference = as<ReferenceExpression>(e)) return reference->declaration;
        if (const auto* const cast = as<CastExpression>(e))
            e = cast->operand;
        else if (const auto* const unary = as<UnaryExpression>(e))
            e = unary->operand;
        else
            break;
    }
    return nullptr;
}

// Whether it is `(_segment)&x`.
bool is_address(const Expression* e) {
    while (const auto* const c = as<CastExpression>(e)) e = c->operand;
    const auto* const u = as<UnaryExpression>(e);
    return u != nullptr && u->op == UnaryOperator::AddressOf;
}

Base base_of(const Based& based, const Target& target) {
    Base base;
    switch (based.kind) {
    case Based::Kind::Void: base.kind = Base::Kind::Void; break;
    case Based::Kind::Self: base.kind = Base::Kind::Self; break;
    case Based::Kind::Segment:
        base.kind = Base::Kind::Segment;
        base.name = {Part(text_of_name(based.segment))};
        break;
    case Based::Kind::SegmentOf:
    case Based::Kind::Pointer: {
        // (a variable that is a segment itself is one kind; a pointer whose segment is taken is the other)
        const auto* const variable = as<ValueDeclaration>(named_in(based.expression));
        const front::Type* const type = variable != nullptr ? variable->type.type : nullptr;
        base.kind = type != nullptr && type->kind == TypeKind::Segment ? Base::Kind::SegmentOf : Base::Kind::Pointer;
        if (type != nullptr && target.is_16()) {
            if (is_address(based.expression))
                base.kind = Base::Kind::Address;
            else if (type->is_integer() && type->kind != TypeKind::Segment)
                base.kind = Base::Kind::Number;
            else if (const auto* const p = as<PointerType>(type);
                     p != nullptr && target.of_data(p->to.qualifiers.distance) == Distance::Near)
                base.kind = Base::Kind::NearPointer;
        }
        if (variable != nullptr) base.name = {Part(text_of_name(variable->name))};
        break;
    }
    }
    return base;
}

// A variable in a segment that is named has the name of a far one with cl 1.52c.
TypeRef far_if_in_segment(const TypeRef& of) {
    decorated::Type t = *of;
    if (t.kind == decorated::Type::Kind::Array) t.to = far_if_in_segment(t.to);
    if (t.base.has_value() && t.base->kind == Base::Kind::Segment) {
        t.base.reset();
        t.reach = Reach::Far;
    }
    return std::make_shared<const decorated::Type>(std::move(t));
}

} // namespace

Compiler LinkerNames::compiler() const {
    if (target_.is_16()) return Compiler::Visual152;
    return target_.version < 1000 ? Compiler::Visual20 : Compiler::Visual40;
}

Reach LinkerNames::data_reach(Distance distance) const {
    if (!target_.is_16()) return Reach::Near;
    const Reach reach = reach_of(target_.of_data(distance));
    // (in the huge model things are far; only what a pointer leads to is huge)
    return distance == Distance::Default && reach == Reach::Huge ? Reach::Far : reach;
}
Reach LinkerNames::code_reach(Distance distance) const {
    return target_.is_16() ? reach_of(target_.of_code(distance)) : Reach::Near;
}

Part LinkerNames::part(const Declaration& d, const std::vector<front::TemplateArgument*>& arguments) const {
    const std::string text = d.name != nullptr ? *d.name : kUnnamed;
    if (arguments.empty()) return Part(text);
    std::vector<decorated::TemplateArgument> given;
    for (const front::TemplateArgument* a : arguments) {
        if (a->type) {
            given.push_back(decorated::TemplateArgument{.value = type(a->type)});
        } else if (const auto* const integer = as<IntegerExpression>(a->value)) {
            given.push_back(decorated::TemplateArgument{.value = static_cast<std::int64_t>(integer->value)});
        } else {
            const Declaration* const named = named_in(a->value);
            if (const auto* const function = as<FunctionDeclaration>(named))
                given.push_back(decorated::TemplateArgument{.value = Address{of(*function)}});
            else if (const auto* const variable = as<VariableDeclaration>(named))
                given.push_back(decorated::TemplateArgument{.value = Address{of(*variable)}});
            else
                given.push_back(decorated::TemplateArgument{.value = std::int64_t{0}});
        }
    }
    return Part(text, std::move(given));
}

// The names of the classes, namespaces and functions a scope is in.
decorated::Name LinkerNames::around(const Scope* scope, int block) const {
    decorated::Name out;
    for (; scope != nullptr; scope = scope->outer()) {
        const Declaration* const owner = scope->owner();
        if (owner == nullptr) continue;
        if (const auto* const c = as<ClassDeclaration>(owner)) {
            out.insert(out.begin(), part(*c, c->template_arguments));
        } else if (owner->kind == DeclarationKind::Namespace) {
            const std::string own = "?%" + source_ + std::to_string(owner->at.line);
            out.insert(out.begin(), owner->name != nullptr ? part(*owner, {}) : Part(own));
        } else if (const auto* const f = as<FunctionDeclaration>(owner)) {
            // (all that is around the function is in its own name)
            out.insert(out.begin(),
                       Part(Local{has_c_name(*f) ? c_function_part(text_of_name(f->name)) : of(*f), block}));
            break;
        }
    }
    return out;
}

decorated::Name LinkerNames::name(const ClassDeclaration& c) const {
    // (the older compilers do not say of a class in a function that it is in one)
    decorated::Name out = around(c.scope, 1);
    if (compiler() != Compiler::Visual40) std::erase_if(out, [](const Part& p) { return p.local.has_value(); });
    out.push_back(part(c, c.template_arguments));
    return out;
}
std::vector<decorated::Name> LinkerNames::names(const std::vector<const ClassDeclaration*>& path) const {
    std::vector<decorated::Name> out;
    for (const ClassDeclaration* c : path) out.push_back(name(*c));
    return out;
}

TypeRef LinkerNames::pointed(QualifiedType to) const {
    if (target_.is_16() && target_.model == Model::Huge && to.qualifiers.distance == Distance::Default &&
        !to->is_class() && !to->is_function())
        to.qualifiers.distance = Distance::Huge;
    return type(to);
}

TypeRef LinkerNames::type(QualifiedType t) const {
    decorated::Type out;
    out.qualifiers = qualifiers_of(t.qualifiers);
    out.reach = data_reach(t.qualifiers.distance);
    if (t.qualifiers.based != nullptr) out.base = base_of(*t.qualifiers.based, target_);
    if (const auto* const pointer = as<PointerType>(t.type)) {
        out.kind = decorated::Type::Kind::Pointer;
        out.to = pointed(pointer->to);
    } else if (const auto* const reference = as<ReferenceType>(t.type)) {
        out.kind = decorated::Type::Kind::Reference;
        out.to = pointed(reference->to);
    } else if (const auto* const array = as<ArrayType>(t.type)) {
        // (what is said of an array is said of its elements)
        QualifiedType element = array->element;
        element.qualifiers.is_const |= t.qualifiers.is_const;
        element.qualifiers.is_volatile |= t.qualifiers.is_volatile;
        if (element.qualifiers.distance == Distance::Default) element.qualifiers.distance = t.qualifiers.distance;
        if (element.qualifiers.based == nullptr) element.qualifiers.based = t.qualifiers.based;
        out.kind = decorated::Type::Kind::Array;
        out.qualifiers = {};
        out.to = type(element);
        out.count = array->count.value_or(0);
    } else if (const auto* const function = as<front::FunctionType>(t.type)) {
        out.kind = decorated::Type::Kind::Function;
        out.function = function_type(*function, nullptr);
    } else if (const auto* const member = as<MemberPointerType>(t.type)) {
        out.kind = decorated::Type::Kind::MemberPointer;
        const auto* const of = as<ClassType>(member->of);
        const ClassDeclaration* const c = of != nullptr ? of->declaration : nullptr;
        if (c != nullptr) out.name = name(*c);
        if (const auto* const f = as<front::FunctionType>(member->to.type)) {
            decorated::Type to;
            to.kind = decorated::Type::Kind::Function;
            to.function = function_type(*f, c);
            out.to = std::make_shared<const decorated::Type>(std::move(to));
        } else {
            out.to = type(member->to);
        }
    } else if (const auto* const c = as<ClassType>(t.type)) {
        out.kind = decorated::Type::Kind::Named;
        out.tag = tag_of(c->declaration->key);
        out.name = name(*c->declaration);
    } else if (const auto* const e = as<EnumType>(t.type)) {
        out.kind = decorated::Type::Kind::Named;
        out.tag = Tag::Enum;
        out.name = around(e->declaration->scope, 1);
        if (compiler() != Compiler::Visual40)
            std::erase_if(out.name, [](const Part& p) { return p.local.has_value(); });
        out.name.push_back(part(*e->declaration, {}));
    } else {
        out.basic = basic_of(t->kind);
    }
    return std::make_shared<const decorated::Type>(std::move(out));
}

// A member function that says nothing else gets `this` in a register, or, in 16-bit code, is __pascal. With `...` it is
// __cdecl.
decorated::FunctionType LinkerNames::function_type(const front::FunctionType& f,
                                                   const ClassDeclaration* member_of) const {
    decorated::FunctionType out;
    out.result = type(f.result);
    for (const QualifiedType& p : f.written.empty() ? f.parameters : f.written) out.parameters.push_back(type(p));
    out.open_ended = f.variadic;
    front::Convention convention = f.convention;
    if (convention == front::Convention::Default) {
        if (member_of == nullptr)
            convention = target_.convention;
        else
            convention = target_.is_16() ? front::Convention::Pascal : front::Convention::Thiscall;
        if (f.variadic) convention = front::Convention::Cdecl;
    }
    switch (convention) {
    case front::Convention::Pascal: out.convention = decorated::Convention::Pascal; break;
    case front::Convention::Stdcall: out.convention = decorated::Convention::Stdcall; break;
    case front::Convention::Fastcall: out.convention = decorated::Convention::Fastcall; break;
    case front::Convention::Thiscall: out.convention = decorated::Convention::Thiscall; break;
    case front::Convention::Default:
    case front::Convention::Cdecl: out.convention = decorated::Convention::Cdecl; break;
    }
    out.reach = code_reach(f.distance);
    if (member_of != nullptr) {
        out.self = qualifiers_of(f.of_this);
        out.self_reach = data_reach(f.of_this.distance != Distance::Default ? f.of_this.distance : member_of->distance);
    }
    return out;
}

decorated::FunctionType LinkerNames::function_type(const FunctionDeclaration& f) const {
    const bool for_object = f.of != nullptr && !f.is_static_member && f.op != Operator::New && f.op != Operator::Delete;
    decorated::FunctionType out = function_type(*f.function_type(), for_object ? f.of : nullptr);
    if (f.special == SpecialMember::Constructor || f.special == SpecialMember::Destructor) out.result = nullptr;
    // (what it gives back lies nowhere: for a class or an enum 1.52c says there whether the function itself is far, for
    // a const number nothing)
    if (target_.is_16() && out.result != nullptr &&
        (out.result->kind == decorated::Type::Kind::Named || out.result->kind == decorated::Type::Kind::Basic)) {
        decorated::Type result = *out.result;
        result.reach = result.kind == decorated::Type::Kind::Named ? out.reach : Reach::Near;
        out.result = std::make_shared<const decorated::Type>(std::move(result));
    }
    // (an array or a function that is an argument is named as it is written)
    for (std::size_t i = 0; i < std::min(f.parameters.size(), out.parameters.size()); ++i)
        if (f.parameters[i] != nullptr && f.parameters[i]->written) out.parameters[i] = type(f.parameters[i]->written);
    return out;
}

decorated::Function LinkerNames::parts_of(const FunctionDeclaration& f) const {
    decorated::Function out;
    out.special = special_of(f);
    out.type = function_type(f);
    if (f.of != nullptr) {
        out.name = name(*f.of);
        const bool is_static = f.is_static_member || f.op == Operator::New || f.op == Operator::Delete;
        out.member = Member{.access = access_of(f.access),
                            .kind = is_static      ? Member::Kind::Static
                                    : f.is_virtual ? Member::Kind::Virtual
                                                   : Member::Kind::Plain};
    } else {
        out.name = around(f.scope, 1);
        std::erase_if(out.name, [](const Part& p) { return p.local.has_value(); }); // (declared in a function's body)
    }
    // (an instance of a function template has the name of a plain function: all it is made for is in its parameters)
    if (out.special == Special::None) out.name.push_back(part(f, {}));
    return out;
}

std::string LinkerNames::of(const FunctionDeclaration& f) const {
    if (f.link_name != nullptr) return *f.link_name;
    return has_c_name(f) ? object_name(unit_, f) : function_name(parts_of(f), compiler());
}

std::string LinkerNames::of(const VirtualEntry& entry) const {
    if (entry.is_direct()) return of(*entry.function);
    decorated::Function function = parts_of(*entry.function);
    function.thunk = Thunk{.by = entry.adjust, .displacement = entry.displacement};
    return function_name(function, compiler());
}

std::string LinkerNames::of(const VariableDeclaration& v, int block) const {
    if (v.link_name != nullptr) return *v.link_name;
    const auto* const c = v.scope != nullptr ? as<ClassDeclaration>(v.scope->owner()) : nullptr;
    const bool local_static = v.is_local && v.storage == Storage::Static;
    if (c == nullptr && !local_static && v.linkage == Linkage::C) return object_name(unit_, v);
    Data data;
    data.type = far_if_in_segment(type(v.type));
    data.name = around(v.scope, block);
    if (local_static) {
        const bool in_c = v.linkage == Linkage::C;
        data.kind = in_c ? Data::Kind::LocalOfC : Data::Kind::LocalStatic;
    } else {
        std::erase_if(data.name, [](const Part& p) { return p.local.has_value(); }); // (`extern int x;` in a function)
        if (c != nullptr) data.kind = static_cast<Data::Kind>(access_of(v.access));  // (the first three are the same)
    }
    data.name.push_back(part(v, {}));
    return data_name(data, compiler());
}

std::string LinkerNames::of(const ClassDeclaration& c, Special special, const decorated::FunctionType& type,
                            bool is_virtual, const std::optional<Thunk>& thunk) const {
    // (the one that destroys and gives back is as open as the destructor itself; the others are public)
    const bool is_deleting =
        special == Special::VectorDeletingDestructor || special == Special::ScalarDeletingDestructor;
    const FunctionDeclaration* const destructor = is_deleting ? destructor_of(c) : nullptr;
    const Member member{.access = access_of(destructor != nullptr ? destructor->access : front::Access::Public),
                        .kind = is_virtual ? Member::Kind::Virtual : Member::Kind::Plain};
    return function_name({.name = name(c), .special = special, .type = type, .member = member, .thunk = thunk},
                         compiler());
}

std::string LinkerNames::virtual_table(const ClassDeclaration& c,
                                       const std::vector<const ClassDeclaration*>& path) const {
    return virtual_table_name(name(c), names(path), compiler(), data_reach(Distance::Default));
}
std::string LinkerNames::virtual_base_table(const ClassDeclaration& c,
                                            const std::vector<const ClassDeclaration*>& path) const {
    return virtual_base_table_name(name(c), names(path), compiler(), data_reach(Distance::Default));
}

} // namespace cb::build::front::cplusplus
