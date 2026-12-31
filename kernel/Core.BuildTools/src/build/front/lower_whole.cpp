#include "build/front/lower_whole.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "build/front/assembler.hpp"
#include "build/front/call_rules.hpp"
#include "build/front/library_functions.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

using namespace codegen32::whole;       // Function, Node, Step, Type ...
using codegen16::SymbolId;
using front::Symbol;
using WholeType = codegen32::whole::Type;
using FrontType = front::Type;

Op binary_of(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Multiply: return Op::Mul;
    case BinaryOperator::Divide: return Op::Div;
    case BinaryOperator::Remainder: return Op::Mod;
    case BinaryOperator::Add: return Op::Add;
    case BinaryOperator::Subtract: return Op::Sub;
    case BinaryOperator::ShiftLeft: return Op::Shl;
    case BinaryOperator::ShiftRight: return Op::Shr;
    case BinaryOperator::And: return Op::And;
    case BinaryOperator::Xor: return Op::Xor;
    case BinaryOperator::Or: return Op::Or;
    default: throw NotTaken("an operator of another kind");
    }
}

// The functions of numbers that /Oi does without a call of their own.
std::optional<Math> math_of(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, Math>, 17> kAll{{{"fabs", Math::Fabs}, {"sqrt", Math::Sqrt}, {"sin", Math::Sin}, {"cos", Math::Cos}, {"tan", Math::Tan}, {"atan", Math::Atan},
                                                                          {"atan2", Math::Atan2}, {"log", Math::Log}, {"log10", Math::Log10}, {"exp", Math::Exp}, {"pow", Math::Pow}, {"fmod", Math::Fmod},
                                                                          {"acos", Math::Acos}, {"asin", Math::Asin}, {"cosh", Math::Cosh}, {"sinh", Math::Sinh}, {"tanh", Math::Tanh}}};
    const auto at = std::ranges::find(kAll, name, &std::pair<std::string_view, Math>::first);
    return at == kAll.end() ? std::nullopt : std::optional(at->second);
}

class WholeLowering {
public:
    WholeLowering(Unit& unit, const FunctionDeclaration& function)
        : unit_(unit), types_(unit.types), target_(unit.target), function_(function), out_(std::make_unique<LoweredWhole>()), f_(out_->function) {
        out_->joins_texts = target_.joins_texts;
    }

    std::unique_ptr<LoweredWhole> run() {
        about_the_function();
        f_.end_line = out_->lines.of(function_.end);
        inner(function_.body);
        if (f_.body.empty() || (f_.body.back().kind != Step::Kind::Return && f_.body.back().kind != Step::Kind::Jump)) {
            step(Step::Kind::Return);
            f_.body.back().line = out_->lines.of(function_.end);
        }
        if (!f_.scopes.empty()) leave_scopes();
        if (function_.frame != nullptr) bodies_of_the_frame(*function_.frame);
        f_.labels = labels_ + 1;
        if (!f_.scopes.empty()) f_.scope_table = symbol({Symbol::Kind::ScopeTable, nullptr, nullptr, nullptr});
        return std::move(out_);
    }

private:
    struct Loop {
        int break_label = 0;
        int continue_label = 0;     // 0: a switch
        Loop* outer = nullptr;
    };

    // ---- types
    WholeType type_of(const FrontType* t) const {
        if (t->is_void()) return WholeType::Void;
        if (t->is_class() || t->kind == TypeKind::Array) return WholeType::Record;
        if (t->is_pointer() || t->kind == TypeKind::Reference || t->is_function()) return WholeType::U32;
        if (t->is_floating()) return types_.size_of(t) == 4 ? WholeType::F32 : WholeType::F64;
        if (!t->is_integer()) throw NotTaken("a type of its own");
        const bool is_unsigned = types_.is_unsigned(t);
        switch (types_.size_of(t)) {
        case 1: return is_unsigned ? WholeType::U8 : WholeType::I8;
        case 2: return is_unsigned ? WholeType::U16 : WholeType::I16;
        case 4: return is_unsigned ? WholeType::U32 : WholeType::I32;
        default: return is_unsigned ? WholeType::U64 : WholeType::I64;
        }
    }
    int bytes_of(QualifiedType t) const { return static_cast<int>(types_.size_of(t)); }

    // ---- names
    SymbolId symbol(const Symbol& s) {
        if (s.declaration != nullptr) needs_understood(unit_, *s.declaration);
        return symbol_in(*out_, s);
    }
    static SymbolId symbol_in(LoweredWhole& in, const Symbol& s) {
        std::vector<Symbol>& all = in.symbols;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Symbol& known = all[i];
            const bool same_text = s.text == known.text || (in.joins_texts && s.text != nullptr && known.text != nullptr && s.text->bytes == known.text->bytes);
            if (known.kind == s.kind && known.declaration == s.declaration && known.name == s.name && same_text && known.size == s.size &&
                known.number.is_same_as(s.number))
                return static_cast<SymbolId>(i + 1);
        }
        all.push_back(s);
        return static_cast<SymbolId>(all.size());
    }
    Node* global(const Symbol& s, Op op = Op::GlobalAddress) {
        Node* const n = make(op, WholeType::U32);
        n->symbol = symbol(s);
        return n;
    }

    int local(const VariableDeclaration* v) {
        const auto [known, is_new] = out_->locals.emplace(v, static_cast<int>(f_.locals.size()));
        if (is_new) {
            codegen32::whole::Local& l = f_.locals.emplace_back();
            l.size = bytes_of(v->type);
            if (l.size == 4 && v->name != nullptr) l.left_over = codegen32::left_over_of(*v->name).value_or(codegen32::LeftOver{});
        }
        return known->second;
    }

    // ---- the function
    struct Calling {
        bool callee_pops = false;
        bool fastcall = false;
        bool this_in_ecx = false;
        const codegen32::whole::Passing* passing = nullptr;     // of #pragma aux: in place of the two above
        const InPlaceCode* code = nullptr;                      // ... that says what is done there, and nothing is called
    };
    static Calling calling(Convention how) {
        switch (how) {
        case Convention::Cdecl: return {};
        case Convention::Stdcall: return {true, false, false};
        case Convention::Fastcall: return {true, true, false};
        case Convention::Thiscall: return {true, false, true};
        default: throw NotTaken("a way of calling of its own");
        }
    }
    Calling calling(const FunctionType& type, Name name, const std::vector<Expression*>* given = nullptr) {
        Calling c = calling(convention_of(unit_, type, name));
        const CallRules* const rules = rules_of(unit_, type, name);
        if (rules == nullptr || !rules->says_how()) return c;
        needs_understood(*rules);
        if (rules->callee_pops) c.callee_pops = *rules->callee_pops;
        const auto plain = as_plain(*rules);
        if (!plain) {
            c.fastcall = c.this_in_ecx = false;
            const AssembledCode code = rules->has_code ? code_of_rules(unit_, *rules) : AssembledCode{};
            c.passing = passing_of(*rules, type, given, code.writes);
            if (rules->has_code) {
                InPlaceCode& made = in_place(code);
                made.writes = static_cast<codegen32::RegSet>(~c.passing->keeps);
                c.code = &made;
            }
        } else if (rules->arguments) {
            c.fastcall = plain->in_registers > 1;
            c.this_in_ecx = plain->in_registers == 1;
        }
        return c;
    }

    // Each argument in the next register that was named, the rest on the stack. (Of a function declared with () the call tells what they are.)
    // `written`: the registers that its code writes.
    const codegen32::whole::Passing* passing_of(const CallRules& rules, const FunctionType& type, const std::vector<Expression*>* given, codegen32::RegSet written) const {
        using R = RegisterSet;
        std::vector<QualifiedType> arguments(type.parameters.begin(), type.parameters.end());
        if (arguments.empty() && given != nullptr)
            for (const Expression* a : *given) arguments.push_back(a->type);
        const auto refused = [] { return NotTaken("#pragma aux with rules of its own"); };
        // One register or a part of it that has room for `size` bytes, or EDX:EAX. (What is above the value is nobody's: an argument is loaded with its
        // whole register, and of a result no more is looked at than its type has. AH and its like are done apart.)
        const auto parts_of = [&](RegisterSet set, int size) {
            codegen32::whole::Parts parts;
            bool is_part = false;
            for (int r = R::kAX; r <= R::kDI; ++r) {
                if (!set.touches(r)) continue;
                const int room = set.has(R::all_32(r)) ? 4 : set.has(R::whole(r)) ? 2 : 1;
                if (r == R::kSP || (room < 4 && size > room)) throw refused();
                is_part |= room < 4;
                const bool is_upper = room == 1 && set.has(R::upper_byte(r));
                parts.push_back({static_cast<codegen32::Reg>(r), is_upper ? 1 : 4, is_upper});
            }
            if (parts.empty() || (parts.size() > 1 && is_part)) throw refused();
            return parts;
        };
        const bool is_void = type_of(type.result.type) == WholeType::Void;
        if ((!rules.has_code && !rules.changes) || (arguments.empty() && given == nullptr)) throw refused();
        if (rules.has_code && (given == nullptr || given->size() > (rules.arguments ? rules.arguments->size() : 0) || (!rules.result && type.result->is_class()))) throw refused();
        codegen32::whole::Passing passing;
        RegisterSet lost, taken;
        if (rules.changes) lost = *rules.changes;
        else
            for (int r = R::kAX; r <= R::kDI; ++r)
                if (r != R::kSP && (written & (1U << r)) != 0) lost.add(R::all_32(r));
        if (given == nullptr)       // (the rest of a register would have to be kept)
            for (int r = R::kAX; r <= R::kDI; ++r)
                if (lost.touches(r) && !lost.has(R::all_32(r))) throw refused();
        if (rules.has_code && !rules.result && !is_void) lost.add(R::all_32(R::kAX));
        for (const RegisterSet& set : rules.arguments.value_or(std::vector<RegisterSet>{})) {
            const std::size_t i = passing.arguments.size();
            if (i == arguments.size()) break;
            const Type* const of = arguments[i].type;
            passing.arguments.push_back(parts_of(set, bytes_of(arguments[i])));
            if (taken.touches(set)) throw refused();
            taken.add(set);
            if (passing.arguments.back().size() != 1 || of->is_floating() || of->is_class() || bytes_of(arguments[i]) > 4) throw refused();
            if (!rules.changes_exactly) lost.add(set);
        }
        if (rules.result) {
            passing.result = parts_of(*rules.result, is_void ? 0 : bytes_of(type.result));
            const bool is_edx_eax = passing.result.size() == 2 && passing.result[0].reg == codegen32::EAX && passing.result[1].reg == codegen32::EDX;
            if ((passing.result.size() != 1 && !is_edx_eax) || type.result->is_floating() || type.result->is_class()) throw refused();
            if (!rules.changes_exactly) lost.add(*rules.result);
        }
        for (int r = RegisterSet::kAX; r <= RegisterSet::kDI; ++r)
            if (!lost.touches(r)) passing.keeps |= static_cast<codegen32::RegSet>(1U << r);
        out_->passings.push_back(std::move(passing));
        return &out_->passings.back();
    }

    void about_the_function() {
        const FunctionType& type = *function_.function_type();
        const Attributes& a = function_.attributes;
        if (a.is_interrupt || a.saves_registers) throw NotTaken("a function of its own kind");
        f_.result = type_of(type.result.type);
        if (f_.result == WholeType::Record) f_.result_size = bytes_of(type.result);
        f_.naked = a.is_naked;
        f_.optimize = function_.options.optimizes;
        f_.framed = function_.options.keeps_frame;
        f_.exact_floats = target_.exact_floats;
        f_.favour_size = function_.options.favour_size;
        f_.gives_registers = target_.gives_registers;
        f_.shortest = f_.gives_registers && f_.favour_size;
        LoweredWhole* const kept = out_.get();
        f_.routine = [kept, &unit = unit_](const char* name) { return symbol_in(*kept, {Symbol::Kind::Routine, nullptr, nullptr, unit.arena.name("_" + std::string(name))}); };
        f_.number = [kept](double value, bool is_single) {
            Symbol s;
            s.kind = Symbol::Kind::Number;
            s.number = Real(value);
            s.size = is_single ? 4 : 8;
            return symbol_in(*kept, s);
        };
        const Calling how = calling(type, function_.name);
        f_.passing = how.passing;
        std::size_t number = 0;
        int at = 0, in_registers = 0;
        for (const ParameterDeclaration* p : function_.parameters) {
            Local& l = f_.locals[static_cast<std::size_t>(local(p))];
            l.parameter = true;
            const WholeType t = type_of(p->type.type);
            const bool fits = t != WholeType::Record && !is_float(t) && !is_long(t);
            const std::size_t i = number++;
            if (how.passing != nullptr && i < how.passing->arguments.size()) {
                l.parts = how.passing->arguments[i];
            } else if (fits && ((how.fastcall && in_registers < 2) || (how.this_in_ecx && in_registers < 1))) {
                l.passed = static_cast<int>(in_registers++ == 0 ? codegen32::ECX : codegen32::EDX);
            } else {
                l.offset = at;
                at += (l.size + 3) & ~3;
            }
        }
        if (how.callee_pops) {
            f_.pops = at;
            f_.pops_pointer = true;
        }
    }

    // ---- nodes
    Node* make(Op op, WholeType type, Node* a = nullptr, Node* b = nullptr) { return f_.make(op, type, a, b); }
    Node* constant(WholeType type, std::uint64_t value) {
        switch (type) {
        case WholeType::I8: return f_.constant(type, static_cast<std::int8_t>(value));
        case WholeType::U8: return f_.constant(type, static_cast<std::uint8_t>(value));
        case WholeType::I16: return f_.constant(type, static_cast<std::int16_t>(value));
        case WholeType::U16: return f_.constant(type, static_cast<std::uint16_t>(value));
        case WholeType::I32: case WholeType::U32: return f_.constant(type, static_cast<std::int32_t>(value));
        default: return f_.constant(type, static_cast<std::int64_t>(value));
        }
    }
    Node* cast(Node* n, WholeType type) {
        if (type == WholeType::Void || type == WholeType::Record || n->type == type) return n;
        if (n->type == WholeType::Record && n->op == Op::Load) return cast(n->a, type);
        if (n->op == Op::Constant && !is_float(type)) return constant(type, static_cast<std::uint64_t>(n->type == WholeType::U32 ? n->value & 0xFFFF'FFFF : n->value));
        return make(Op::Cast, type, n);
    }
    Node* load(Node* address, QualifiedType of) {
        const WholeType type = type_of(of.type);
        Node* const n = make(Op::Load, type, address);
        if (type == WholeType::Record) n->size = bytes_of(of);
        n->is_volatile = of.qualifiers.is_volatile;
        return n;
    }
    Node* add_to_address(Node* address, Node* by) {
        if (by->op == Op::Constant && by->value == 0) return address;
        if (by->op == Op::Constant && (address->op == Op::LocalAddress || address->op == Op::GlobalAddress || address->op == Op::ThreadAddress)) {
            address->value = static_cast<std::int32_t>(address->value + by->value);
            return address;
        }
        return make(Op::Add, WholeType::U32, address, cast(by, WholeType::U32));
    }
    // A number of elements as a number of bytes.
    Node* elements(const Expression* count, QualifiedType of) {
        Node* const n = cast(value(count), WholeType::I32);
        const int size = std::max(bytes_of(of), 1);
        if (n->op == Op::Constant) return constant(WholeType::I32, static_cast<std::uint64_t>(n->value * size));
        return size == 1 ? n : make(Op::Mul, WholeType::I32, n, constant(WholeType::I32, static_cast<std::uint64_t>(size)));
    }

    // ---- where something is
    Node* address(const Expression* e) {
        switch (e->kind) {
        case ExpressionKind::Reference: {
            const auto* d = as<ValueDeclaration>(static_cast<const ReferenceExpression*>(e)->declaration);
            const auto* f = as<FunctionDeclaration>(d);
            const auto* v = as<VariableDeclaration>(d);
            if (f == nullptr && v == nullptr) throw NotTaken("a name of another kind");
            if (v != nullptr && v->is_local && v->storage != Storage::Static) {
                Node* const n = make(Op::LocalAddress, WholeType::U32);
                n->local = local(v);
                return n;
            }
            // (the name of what another module has is that of a pointer to it)
            if (d->attributes.is_import && !(f != nullptr ? f->is_defined : v->is_defined)) return make(Op::Load, WholeType::U32, global({Symbol::Kind::Import, d, nullptr, nullptr}));
            if (v != nullptr && v->attributes.is_thread) return global({Symbol::Kind::Thread, d, nullptr, nullptr}, Op::ThreadAddress);
            return global({Symbol::Kind::Declaration, d, nullptr, nullptr});
        }
        case ExpressionKind::Text: return global({Symbol::Kind::Text, nullptr, static_cast<const TextExpression*>(e), nullptr});
        case ExpressionKind::Unary: {
            const auto* u = static_cast<const UnaryExpression*>(e);
            if (u->op == UnaryOperator::Dereference) return led_to(u->operand);
            break;
        }
        case ExpressionKind::Member: {
            const auto* m = static_cast<const MemberExpression*>(e);
            const auto* field = as<FieldDeclaration>(m->member);
            if (field == nullptr) break;
            Node* const at = add_to_address(m->through_pointer ? led_to(m->object) : address(m->object), constant(WholeType::U32, field->offset));
            if (!field->is_bit_field) return at;
            Node* const bits = make(Op::BitField, type_of(field->type.type), at);
            bits->start = field->bit_offset;
            bits->width = field->bit_width;
            return bits;
        }
        case ExpressionKind::Cast: {
            const auto* c = static_cast<const CastExpression*>(e);
            if (c->cast == CastKind::LvalueToValue || c->cast == CastKind::Qualifiers) return address(c->operand);
            break;
        }
        default: break;
        }
        // A record that is made on the way: where it was put.
        if (e->type->is_class()) return make(Op::Cast, WholeType::U32, value(e));
        throw NotTaken("a place of another kind");
    }
    static const Based* based_of(const FrontType* pointer) {
        const auto* p = as<PointerType>(pointer);
        return p != nullptr ? p->to.qualifiers.based : nullptr;
    }
    // What a pointer leads to; one that is based is a distance from another.
    Node* led_to(const Expression* pointer) {
        const Based* const based = based_of(pointer->type.type);
        Node* const n = value(pointer);
        if (based == nullptr) return n;
        if (based->kind != Based::Kind::Pointer) throw NotTaken("a pointer based on another kind of thing");
        return make(Op::Add, WholeType::U32, value(based->expression), n);
    }

    // ---- expressions
    Node* value(const Expression* e, bool is_used = true) {
        switch (e->kind) {
        case ExpressionKind::Integer: return constant(type_of(e->type.type), static_cast<const IntegerExpression*>(e)->value);
        case ExpressionKind::Floating: {
            Node* const n = make(Op::Number, type_of(e->type.type));
            const Real& v = static_cast<const FloatingExpression*>(e)->value;
            n->number = types_.size_of(e->type) == 4 ? static_cast<double>(v.to_float()) : v.to_double();
            return n;
        }
        case ExpressionKind::Cast: return cast_value(static_cast<const CastExpression*>(e), is_used);
        case ExpressionKind::Unary: return unary_value(static_cast<const UnaryExpression*>(e));
        case ExpressionKind::Binary: return binary_value(static_cast<const BinaryExpression*>(e), is_used);
        case ExpressionKind::Assign: return assign_value(static_cast<const AssignExpression*>(e));
        case ExpressionKind::Conditional: {
            const auto* c = static_cast<const ConditionalExpression*>(e);
            const WholeType type = type_of(e->type.type);
            Node* const n = make(Op::Choose, type, value(c->test), cast(value(c->then, is_used), type));
            n->c = cast(value(c->otherwise, is_used), type);
            if (type == WholeType::Record) n->size = bytes_of(e->type);
            return n;
        }
        case ExpressionKind::Call: return call(static_cast<const CallExpression*>(e), is_used);
        case ExpressionKind::ArgumentObject: {
            const auto* o = static_cast<const ArgumentObjectExpression*>(e);
            Node* const n = make(Op::MakeArgument, WholeType::Record, address(o->where), value(o->make, false));
            if (has_alloca(n->b)) throw NotTaken("_alloca in an argument that is an object");
            n->size = bytes_of(o->type);
            return n;
        }
        case ExpressionKind::State: {
            const auto* s = static_cast<const StateExpression*>(e);
            return numbered(Op::State, s->state, s->is_whole ? 4 : 1);
        }
        case ExpressionKind::RunCleanup: return numbered(Op::RunCleanup, static_cast<const RunCleanupExpression*>(e)->index, 0);
        case ExpressionKind::Member:
            if (!e->is_lvalue) return load(address(e), e->type);        // (of a record that is only a value: f().x)
            break;
        default: break;
        }
        // A place whose value nobody wants: it is read all the same when it is volatile.
        if (!is_used && (e->type->kind == TypeKind::Array || e->type->is_function())) return address(e);
        if (!is_used && e->is_lvalue) return e->type.qualifiers.is_volatile || !e->type->is_scalar() ? load(address(e), e->type) : address(e);
        throw NotTaken("an expression of another kind");
    }

    Node* cast_value(const CastExpression* c, bool is_used) {
        const FrontType* const to = c->type.type;
        switch (c->cast) {
        case CastKind::LvalueToValue: return load(address(c->operand), {to, c->operand->type.qualifiers});
        case CastKind::ArrayToPointer: case CastKind::FunctionToPointer: return address(c->operand);
        case CastKind::ToVoid: return value(c->operand, false);
        case CastKind::PointerBased:
            return made_based(c);
        case CastKind::ToBoolean: {
            Node* const n = value(c->operand);
            Node* const not_nothing = make(Op::Compare, WholeType::I32, n, is_float(n->type) ? make(Op::Number, n->type) : constant(n->type, 0));
            not_nothing->relation = codegen32::Relation::NotEqual;
            return cast(not_nothing, type_of(to));
        }
        case CastKind::Integer: case CastKind::Pointer: case CastKind::PointerDistance: case CastKind::NullPointer: case CastKind::Qualifiers: case CastKind::PointerToInteger:
        case CastKind::IntegerToPointer: case CastKind::IntegerToFloating: case CastKind::FloatingToInteger: case CastKind::Floating: case CastKind::Reinterpret:
            if (const auto* const f = as<FloatingExpression>(c->operand); f != nullptr && f->type->kind == TypeKind::Float && to->is_floating()) {
                Node* const n = make(Op::Number, type_of(to));
                n->number = static_cast<double>(f->value.to_float());
                return n;
            }
            return cast(value(c->operand, is_used), type_of(to));
        default: throw NotTaken("a conversion of another kind");
        }
    }

    // A pointer that is based made one of another kind: the distance from its new base.
    Node* made_based(const CastExpression* c) {
        const Based *from = based_of(c->operand->type.type), *to = based_of(c->type.type);
        for (const Based* b : {from, to})
            if (b != nullptr && b->kind != Based::Kind::Pointer) throw NotTaken("a pointer based on another kind of thing");
        Node* const n = value(c->operand);
        if (n->op == Op::Constant && n->value == 0) return n;       // (a null pointer is 0 in each)
        Node* const place = from != nullptr ? make(Op::Add, WholeType::U32, n, value(from->expression)) : cast(n, WholeType::U32);
        return to != nullptr ? make(Op::Sub, WholeType::U32, place, value(to->expression)) : place;
    }

    Node* unary_value(const UnaryExpression* u) {
        const WholeType type = type_of(u->type.type);
        switch (u->op) {
        case UnaryOperator::Plus: return value(u->operand);
        case UnaryOperator::Minus: return make(Op::Negate, type, cast(value(u->operand), type));
        case UnaryOperator::Complement: return make(Op::Complement, type, cast(value(u->operand), type));
        case UnaryOperator::Not: return cast(make(Op::Not, WholeType::I32, only_whether(value(u->operand))), type);
        case UnaryOperator::AddressOf: return address(u->operand);
        case UnaryOperator::Dereference:     // (nobody wants what is there: it is read all the same when it is volatile)
            return u->type.qualifiers.is_volatile && u->type->is_scalar() ? load(led_to(u->operand), u->type) : led_to(u->operand);
        default: break;
        }
        const bool adds = u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PostIncrement;
        const auto* pointer = as<PointerType>(u->type.type);
        Node* one = nullptr;
        if (is_float(type)) {
            one = make(Op::Number, type);
            one->number = 1;
        } else {
            one = constant(type, pointer != nullptr ? types_.size_of(pointer->to) : 1);
        }
        Node* const n = update(type, type, u->operand, adds ? Op::Add : Op::Sub, one);
        n->old_value = u->op == UnaryOperator::PostIncrement || u->op == UnaryOperator::PostDecrement;
        return n;
    }

    static bool works_on_low_bits(Op op) { return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl; }

    // `to` `binary`= by, worked out as `wide`.
    Node* update(WholeType type, WholeType wide, const Expression* to, Op binary, Node* by) {
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        const bool are_numbers = !is_float(type) && !is_float(wide);
        // (in the place itself, when no bit is lost by that)
        if (are_numbers && size_of(type) <= 4 && (works_on_low_bits(binary) || (binary == Op::Shr && size_of(wide) <= 4))) wide = type;
        Node* const at = address(to);
        Node* const n = make(Op::Update, type, at, cast(by, shifts ? WholeType::U32 : wide));
        n->binary = binary;
        n->wide = wide;
        n->is_volatile = to->type.qualifiers.is_volatile;
        return n;
    }

    Node* binary_value(const BinaryExpression* b, bool is_used) {
        const WholeType type = type_of(b->type.type);
        if (b->op == BinaryOperator::Comma) {
            Node* const first = value(b->left, false);
            Node* const n = make(Op::Comma, type, first, value(b->right, is_used));
            if (type == WholeType::Record) n->size = bytes_of(b->type);
            return n;
        }
        if (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr) {
            Node* const left = value(b->left);
            return cast(make(b->op == BinaryOperator::LogicalAnd ? Op::AndAnd : Op::OrOr, WholeType::I32, left, value(b->right)), type);
        }
        if (const auto relation = relation_of(b->op)) {
            const WholeType of = type_of(b->left->type.type);
            Node* const left = cast(value(b->left), of);
            Node* const n = make(Op::Compare, WholeType::I32, left, cast(value(b->right), of));
            n->relation = *relation;
            if ((*relation == codegen32::Relation::Equal || *relation == codegen32::Relation::NotEqual) && n->b->op == Op::Constant && n->b->value == 0) only_whether(left);
            return cast(n, type);
        }
        const Op op = binary_of(b->op);
        if (const auto* p = as<PointerType>(b->type.type)) {                    // a pointer and a number of elements
            Node* const left = value(b->left);
            Node* const by = elements(b->right, p->to);
            if (op == Op::Add) return add_to_address(left, by);
            if (by->op == Op::Constant) return add_to_address(left, constant(WholeType::I32, static_cast<std::uint64_t>(-by->value)));
            return make(op, type, left, cast(by, type));
        }
        if (const auto* p = as<PointerType>(b->left->type.type)) {              // how far two are apart
            Node* const left = cast(value(b->left), WholeType::I32);
            Node* const bytes = make(Op::Sub, WholeType::I32, left, cast(value(b->right), WholeType::I32));
            const int size = bytes_of(p->to);
            return cast(size <= 1 ? bytes : make(Op::Div, WholeType::I32, bytes, constant(WholeType::I32, static_cast<std::uint64_t>(size))), type);
        }
        Node* const left = cast(value(b->left), type);
        return make(op, type, left, cast(value(b->right), op == Op::Shl || op == Op::Shr ? WholeType::U32 : type));
    }

    Node* assign_value(const AssignExpression* a) {
        const WholeType type = type_of(a->type.type);
        if (a->has_operator) {
            const auto* p = as<PointerType>(a->type.type);
            return update(type, p != nullptr ? type : type_of(a->worked_out_as), a->to, binary_of(a->op), p != nullptr ? elements(a->value, p->to) : value(a->value));
        }
        Node* const at = address(a->to);
        Node* const n = make(Op::Assign, type, at, cast(value(a->value), type));
        if (type == WholeType::Record) n->size = bytes_of(a->type);
        n->is_volatile = a->to->type.qualifiers.is_volatile;
        return n;
    }

    // ---- calls
    // What the compiler does itself whatever is said about it, or with /Oi.
    Node* known_function(const CallExpression* c, bool is_used) {
        const auto* r = as<ReferenceExpression>(c->function);
        const auto* f = r != nullptr ? as<FunctionDeclaration>(r->declaration) : nullptr;
        if (f == nullptr || f->storage == Storage::Static || f->is_defined) return nullptr;
        const std::string_view name = *f->name;
        const std::size_t count = c->arguments.size();
        if (name == "_alloca" && count == 1) return make(Op::Alloca, WholeType::U32, cast(value(c->arguments[0]), WholeType::U32));
        if (name == "_exception_code" && count == 0) {
            if (handled_ < 0) throw NotTaken("an exception's code outside its handler");
            return constant_of_scope(Op::ExceptionCode, type_of(c->type.type));
        }
        if (name == "_exception_info" && count == 0) {
            if (!in_filter_) throw NotTaken("an exception's information outside its filter");
            return make(Op::ExceptionInfo, WholeType::U32);
        }
        if (name == "_abnormal_termination" && count == 0) {        // (the library's, whatever the command line says of calls)
            Node* const n = make(Op::Call, WholeType::I32, make(Op::GlobalAddress, WholeType::U32));
            n->a->symbol = f_.routine("_abnormal_termination");
            return cast(n, type_of(c->type.type));
        }
        if (!r->in_place) return nullptr;
        // (without optimization only /Oi asks for them)
        if (const auto known = library_function(*f); known && (f_.optimize || target_.intrinsics)) return in_place(*known, c, is_used);
        const auto math = math_of(name);
        if (!math || count == 0 || type_of(c->type.type) != WholeType::F64) return nullptr;
        const bool takes_two = *math == Math::Atan2 || *math == Math::Pow || *math == Math::Fmod;
        if (count != (takes_two ? 2u : 1u) || std::ranges::any_of(c->arguments, [&](const Expression* a) { return type_of(a->type.type) != WholeType::F64; })) return nullptr;
        Node* const n = make(Op::Math, WholeType::F64, value(c->arguments[0]));
        n->math = *math;
        if (takes_two) n->b = value(c->arguments[1]);
        return n;
    }
    // A value that is asked for more than once, or after memory has changed: the address of a name as it is, all else in a variable, which `first` sets.
    std::function<Node*()> kept(Node* v, Node*& first) {
        if (v->op == Op::Constant || v->op == Op::LocalAddress || v->op == Op::GlobalAddress) return [this, v] {
            Node* const again = make(v->op, v->type);
            *again = *v;
            return again;
        };
        const int local = static_cast<int>(f_.locals.size());
        f_.locals.emplace_back();
        const auto at = [this, local] {
            Node* const a = make(Op::LocalAddress, WholeType::U32);
            a->local = local;
            return a;
        };
        first = after(first, make(Op::Assign, WholeType::U32, at(), v));
        return [this, at] { return make(Op::Load, WholeType::U32, at()); };
    }
    // A value that is asked for once: worked out now when that may do something, so that the arguments have their order.
    Node* settled(Node* v, Node*& first) { return only_reads(v) ? v : kept(v, first)(); }
    static bool only_reads(const Node* n) {
        while (n->op == Op::Cast || n->op == Op::Load) n = n->a;
        return n->op == Op::Constant || n->op == Op::LocalAddress || n->op == Op::GlobalAddress;
    }
    Node* after(Node* first, Node* then) { return first == nullptr ? then : make(Op::Comma, then->type, first, then); }
    Node* length_of(Node* text) { return make(Op::Length, WholeType::U32, text); }
    // From `from` to `to`, so many bytes: a number of them as a value or as a record of that size.
    Node* moved(Node* to, Node* from, Node* count) {
        const std::int64_t n = count->op == Op::Constant ? count->value : -1;
        if (n == 0) return nullptr;
        if (n < 0) {
            Node* const m = make(Op::Move, WholeType::Void, to, from);
            m->c = count;
            m->size = 1;
            m->in_fours = true;
            return m;
        }
        const WholeType type = n == 1 ? WholeType::U8 : n == 2 ? WholeType::U16 : n == 4 ? WholeType::U32 : WholeType::Record;
        Node* const what = make(Op::Load, type, from);
        Node* const m = make(Op::Assign, type, to, what);
        if (type == WholeType::Record) what->size = m->size = static_cast<int>(n);
        return m;
    }
    Node* filled(Node* at, Node* with, Node* count) {
        with = cast(with, WholeType::U8);
        const std::int64_t n = count->op == Op::Constant ? count->value : -1;
        if (n == 0) return nullptr;
        if (n == 1) return make(Op::Assign, WholeType::U8, at, with);
        with = with->op == Op::Constant ? constant(WholeType::U32, static_cast<std::uint64_t>(with->value) * 0x0101'0101) : make(Op::Mul, WholeType::U32, cast(with, WholeType::U32), constant(WholeType::U32, 0x0101'0101));
        if (n == 2 || n == 4) return make(Op::Assign, n == 2 ? WholeType::U16 : WholeType::U32, at, cast(with, n == 2 ? WholeType::U16 : WholeType::U32));
        Node* const m = make(Op::Fill, WholeType::Void, at, with);
        m->c = count;
        m->size = 1;
        m->in_fours = true;
        return m;
    }
    // The bytes of a text that stands in the call, with its 0.
    static std::optional<std::uint32_t> known_length(const Expression* e) {
        while (const auto* c = as<CastExpression>(e)) e = c->operand;
        const auto* const t = as<TextExpression>(e);
        if (t == nullptr || t->is_wide) return std::nullopt;
        const std::size_t end = t->bytes.find('\0');
        return end == std::string::npos ? std::nullopt : std::optional(static_cast<std::uint32_t>(end + 1));
    }
    // A function of the library done here.
    Node* in_place(LibraryFunction function, const CallExpression* c, bool is_used) {
        using enum LibraryFunction;
        const WholeType type = type_of(c->type.type);
        const auto argument = [&](std::size_t i, WholeType t) { return cast(value(c->arguments[i]), t); };
        const auto address_in = [&](std::size_t i) { return argument(i, WholeType::U32); };
        switch (function) {
        case Abs: return cast(make(Op::Absolute, WholeType::I32, argument(0, WholeType::I32)), type);
        case RotateLeft: case RotateRight: {
            Node *what = argument(0, WholeType::U32), *first = nullptr;
            Node* const by = argument(1, WholeType::U32);
            if (!only_reads(by)) what = settled(what, first);
            return cast(after(first, make(function == RotateLeft ? Op::RotateLeft : Op::RotateRight, WholeType::U32, what, by)), type);
        }
        case Strlen:
            if (const auto n = known_length(c->arguments[0])) return constant(type, *n - 1);
            return cast(make(Op::Sub, WholeType::U32, length_of(address_in(0)), constant(WholeType::U32, 1)), type);
        case Strcmp: {
            Node* const one = address_in(0);
            return cast(make(Op::CompareStrings, WholeType::I32, one, address_in(1)), type);
        }
        case Memcmp: {
            Node* const n = make(Op::CompareBytes, WholeType::I32, address_in(0));
            n->b = address_in(1);
            n->c = address_in(2);
            return cast(n, type);
        }
        default: break;
        }
        // Those that give their first argument back: it is worked out first when that is wanted, else last; the others from the last to the first.
        Node* first = nullptr;
        std::function<Node*()> to;
        if (is_used) to = kept(address_in(0), first);
        const auto find_to = [&](bool once) {
            if (is_used) return;
            Node* const v = address_in(0);
            if (once) to = [v] { return v; };
            else to = kept(v, first);
        };
        Node* n = nullptr;
        if (function == Memset || function == Memcpy) {
            Node* const count = settled(address_in(2), first);
            Node* const other = settled(argument(1, WholeType::U32), first);
            find_to(true);
            n = function == Memset ? filled(to(), other, count) : moved(to(), other, count);
            if (n == nullptr && !is_used) n = to();
        } else {
            const auto length = known_length(c->arguments[1]);
            const auto from = kept(address_in(1), first);
            find_to(function == Strcpy);
            Node* const at = function == Strcpy ? to() : make(Op::Add, WholeType::U32, to(), make(Op::Sub, WholeType::U32, length_of(to()), constant(WholeType::U32, 1)));
            n = moved(at, from(), length ? constant(WholeType::U32, *length) : length_of(from()));
        }
        n = n == nullptr ? first : after(first, n);
        if (!is_used) return n;
        return cast(n == nullptr ? to() : make(Op::Comma, WholeType::U32, n, to()), type);
    }
    // Of a comparison only whether it is 0 counts.
    static Node* only_whether(Node* n) {
        if (n->op == Op::CompareBytes) n->in_fours = true;
        return n;
    }
    Node* constant_of_scope(Op op, WholeType type) {
        Node* const n = make(op, WholeType::I32);
        n->value = handled_;
        return cast(n, type);
    }

    static bool has_alloca(const Node* n) {
        if (n == nullptr) return false;
        return n->op == Op::Alloca || has_alloca(n->a) || has_alloca(n->b) || has_alloca(n->c) || std::ranges::any_of(n->arguments, [](const Node* a) { return has_alloca(a); });
    }
    Node* call(const CallExpression* c, bool is_used) {
        if (c->is_virtual) throw NotTaken("a virtual call");
        if (Node* const known = known_function(c, is_used)) return known;
        const FrontType* of = c->function->type.type;
        if (const auto* p = as<PointerType>(of)) of = p->to.type;
        const auto* function = as<FunctionType>(of);
        if (function == nullptr) throw NotTaken("a call of another form");
        const auto* r = as<ReferenceExpression>(c->function);
        const Calling how = calling(*function, r != nullptr ? r->declaration->name : nullptr, &c->arguments);
        if (r != nullptr && r->declaration->name != nullptr && r->declaration->name->find("setjmp") != std::string::npos) f_.returns_twice = true;
        Node* const n = make(Op::Call, type_of(c->type.type));
        if (n->type == WholeType::Record) {
            n->size = bytes_of(c->type);
        }
        for (const Expression* a : c->arguments) {
            Node* const v = value(a);
            n->arguments.push_back(cast(v, type_of(a->type.type)));
        }
        n->callee_pops = how.callee_pops;
        n->pops_unknown = unit_.target.is_rebuild && unit_.target.is_shortest && is_convention_unknown(*c, *function);
        n->fastcall = how.fastcall;
        n->this_in_ecx = how.this_in_ecx;
        n->passing = how.passing;
        if (n->passing != nullptr && std::ranges::any_of(n->arguments, [](const Node* a) { return a->op == Op::MakeArgument; })) throw NotTaken("an object as an argument of a function with a convention of its own");
        if (how.code != nullptr) {
            n->op = Op::InPlace;
            n->code = how.code;
            return n;
        }
        n->a = c->function->type->is_function() ? address(c->function) : value(c->function);
        return n;
    }

    // ---- statements
    Step& step(Step::Kind kind, int label = -1, Node* v = nullptr) {
        regions_of_steps_.push_back(region_);
        Step& s = f_.body.emplace_back();
        s.kind = kind;
        s.label = label;
        s.value = v;
        s.line = std::exchange(line_, 0);
        return s;
    }
    int new_label() { return ++labels_; }
    // To `label` when the test is `when`.
    void branch(const Expression* test, int label, bool when) {
        if (const auto* i = as<IntegerExpression>(test)) {
            if ((i->value != 0) == when) step(Step::Kind::Jump, label);
            return;
        }
        Node* const v = only_whether(value(test));
        step(Step::Kind::Branch, label, v).when = when;
    }
    void loop_body(const Statement* s, Loop& loop) {
        loop.outer = std::exchange(loops_, &loop);
        inner(s);
        loops_ = loop.outer;
    }

    void inner(const Statement* s) {
        const auto evaluated = [&](const Expression* e) {
            Node* const v = value(e, false);
            step(Step::Kind::Evaluate, -1, v);
        };
        if (s->kind != StatementKind::Compound && s->kind != StatementKind::Label && s->kind != StatementKind::Case && s->kind != StatementKind::Default) line_ = out_->lines.of(s);
        switch (s->kind) {
        case StatementKind::Empty: break;
        case StatementKind::Expression: evaluated(static_cast<const ExpressionStatement*>(s)->expression); break;
        case StatementKind::Declaration:
            for (const Declaration* d : static_cast<const DeclarationStatement*>(s)->declarations)
                if (const auto* v = as<VariableDeclaration>(d); v != nullptr && v->is_local && v->storage != Storage::Static && v->initializer != nullptr) {
                    if (v->end.line != 0) line_ = out_->lines.of(v->end);
                    initialize(v);
                }
            break;
        case StatementKind::Compound:
            block(*static_cast<const CompoundStatement*>(s));
            break;
        case StatementKind::If: {
            const auto* i = static_cast<const IfStatement*>(s);
            const int otherwise = new_label();
            branch(i->test, otherwise, false);
            inner(i->then);
            if (i->otherwise == nullptr) {
                step(Step::Kind::Label, otherwise);
                break;
            }
            const int end = new_label();
            line_ = out_->lines.of(i->at_else);
            step(Step::Kind::Jump, end);
            step(Step::Kind::Label, otherwise);
            inner(i->otherwise);
            step(Step::Kind::Label, end);
            break;
        }
        case StatementKind::While: case StatementKind::For: {
            const auto* w = as<WhileStatement>(s);
            const auto* f = as<ForStatement>(s);
            if (f != nullptr && f->first != nullptr) {
                // (it has the line of the whole head)
                if (const auto* e = as<ExpressionStatement>(f->first)) evaluated(e->expression);
                else inner(f->first);
                line_ = out_->lines.of(s);
            }
            Loop loop{new_label(), new_label(), nullptr};
            const int top = f != nullptr && f->step != nullptr ? new_label() : loop.continue_label;
            step(Step::Kind::Label, top);
            if (const Expression* const test = w != nullptr ? w->test : f->test; test != nullptr) branch(test, loop.break_label, false);
            loop_body(w != nullptr ? w->body : f->body, loop);
            if (top != loop.continue_label) {
                step(Step::Kind::Label, loop.continue_label);
                line_ = out_->lines.of(s);
                evaluated(f->step);
            }
            step(Step::Kind::Jump, top);
            step(Step::Kind::Label, loop.break_label);
            break;
        }
        case StatementKind::DoWhile: {
            const auto* w = static_cast<const WhileStatement*>(s);
            Loop loop{new_label(), new_label(), nullptr};
            const int top = new_label();
            step(Step::Kind::Label, top);
            loop_body(w->body, loop);
            step(Step::Kind::Label, loop.continue_label);
            line_ = out_->lines.of(w);
            branch(w->test, top, true);
            step(Step::Kind::Label, loop.break_label);
            break;
        }
        case StatementKind::Break: case StatementKind::Continue: {
            const bool is_break = s->kind == StatementKind::Break;
            const Loop* loop = loops_;
            while (loop != nullptr && !is_break && loop->continue_label == 0) loop = loop->outer;
            if (loop == nullptr) throw NotTaken("a break of another kind");
            step(Step::Kind::Jump, is_break ? loop->break_label : loop->continue_label);
            break;
        }
        case StatementKind::Switch: switch_statement(static_cast<const SwitchStatement*>(s)); break;
        case StatementKind::Case: case StatementKind::Default: {
            const auto known = cases_.find(static_cast<const CaseStatement*>(s));
            if (known == cases_.end()) throw NotTaken("a case of another kind");
            step(Step::Kind::Label, known->second);
            inner(known->first->body);
            break;
        }
        case StatementKind::Goto:
            step(Step::Kind::Jump, label_of(static_cast<const GotoStatement*>(s)->label)); break;
        case StatementKind::Label:
            step(Step::Kind::Label, label_of(static_cast<const LabelStatement*>(s)->label));
            inner(static_cast<const LabelStatement*>(s)->body);
            break;
        case StatementKind::Return: {
            if (apart_) throw NotTaken("a return out of a handler");
            const auto* r = static_cast<const ReturnStatement*>(s);
            Node* const v = r->value == nullptr ? nullptr : cast(value(r->value), f_.result);
            if (in_finally_) step(Step::Kind::Evaluate, -1, stack_of_the_frame());
            step(Step::Kind::Return, -1, v).unwinds = scope_ >= 0;
            break;
        }
        case StatementKind::TryExcept: try_except(static_cast<const TryExceptStatement*>(s)); break;
        case StatementKind::TryFinally: try_finally(static_cast<const TryFinallyStatement*>(s)); break;
        case StatementKind::Leave:
            if (leave_label_ == 0) throw NotTaken("a __leave of another kind");
            step(Step::Kind::Jump, leave_label_);
            break;
        case StatementKind::EndCatch: step(Step::Kind::EndCatch, label_of(static_cast<const EndCatchStatement*>(s)->target)); break;
        case StatementKind::Assembly: assembly({static_cast<const AssemblyStatement*>(s)}); break;
        default: throw NotTaken("a statement of another kind");
        }
        line_ = 0;
    }

    void block(const CompoundStatement& c) {
        std::vector<LoweredWhole::Block>& blocks = out_->blocks;
        const bool has_names = c.scope != nullptr && std::ranges::any_of(c.scope->all(), [](const Declaration* d) { return as<VariableDeclaration>(d) != nullptr; });
        const bool is_told = !f_.optimize && (blocks.empty() || has_names);
        const int around = block_;
        if (is_told) {
            blocks.push_back({c.scope, blocks.empty() ? -1 : around});
            block_ = static_cast<int>(blocks.size()) - 1;
            out_->lines.enter(block_);
        }
        compound(c.statements);
        block_ = around;
        out_->lines.enter(around);
    }
    void compound(const std::vector<Statement*>& all) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i]->kind != StatementKind::Assembly) {
                inner(all[i]);
                continue;
            }
            // (_asm after _asm is one: its jumps are the shorter for it)
            std::vector<const AssemblyStatement*> together;
            for (; i < all.size() && all[i]->kind == StatementKind::Assembly; ++i) together.push_back(static_cast<const AssemblyStatement*>(all[i]));
            --i;
            line_ = out_->lines.of(together.front()->at);
            assembly(together);
            line_ = 0;
        }
    }
    void assembly(const std::vector<const AssemblyStatement*>& statements) {
        std::vector<const AssemblyLine*> lines;
        for (const AssemblyStatement* s : statements)
            for (const AssemblyLine& l : s->lines) lines.push_back(&l);
        const AssembledCode made = assemble(unit_, lines, f_.optimize);
        if (made.bytes.empty() && made.labels.empty()) return;
        Node* const n = make(Op::InPlace, WholeType::Void);
        n->code = &in_place(made);
        step(Step::Kind::Evaluate, -1, n);
    }
    InPlaceCode& in_place(const AssembledCode& made) {
        InPlaceCode& code = out_->assembled.emplace_back();
        code.bytes = made.bytes;
        for (const AssembledCode::Label& l : made.labels) code.labels.push_back({l.at, label_of(l.label)});
        code.writes = made.writes;
        for (const AssembledCode::Patch& p : made.patches) {
            using Kind = AssembledCode::Patch::Kind;
            InPlaceCode::Patch& x = code.patches.emplace_back();
            x.at = p.at;
            x.plus = p.plus;
            x.size = p.size == 1 ? 1 : 4;
            x.modrm = p.modrm;
            x.shortens = p.shortens;
            switch (p.kind) {
            case Kind::Address: case Kind::Relative: x.symbol = symbol({Symbol::Kind::Declaration, p.declaration, nullptr, nullptr}); break;
            case Kind::Import: x.symbol = symbol({Symbol::Kind::Import, p.declaration, nullptr, nullptr}); break;
            case Kind::Local: x.local = local(static_cast<const VariableDeclaration*>(p.declaration)); break;
            case Kind::Label: x.label = label_of(p.label); break;
            case Kind::Segment: case Kind::FarPointer: case Kind::Emulator: break;      // (of 16 bits)
            }
            x.relative = p.kind == Kind::Relative || p.kind == Kind::Label;
        }
        return code;
    }

    int label_of(const LabelDeclaration* l) {
        int& n = named_labels_[l];
        if (n == 0) n = new_label();
        return n;
    }

    void switch_statement(const SwitchStatement* s) {
        Node* v = value(s->value);
        if (size_of(v->type) < 4) v = cast(v, WholeType::I32);
        Loop loop{new_label(), 0, nullptr};
        const std::size_t at = f_.body.size();
        step(Step::Kind::Switch, loop.break_label, v);
        std::vector<Case> cases;
        for (const CaseStatement* c : s->cases) {
            const int label = cases_[c] = new_label();
            if (c->value == nullptr) f_.body[at].label = label;
            else cases.push_back({static_cast<std::int64_t>(static_cast<const IntegerExpression*>(c->value)->value), label});
        }
        const bool is_unsigned = !is_signed(v->type);
        std::ranges::sort(cases, [&](const Case& a, const Case& b) { return is_unsigned ? static_cast<std::uint64_t>(a.value) < static_cast<std::uint64_t>(b.value) : a.value < b.value; });
        f_.body[at].cases = std::move(cases);
        loop_body(s->body, loop);
        step(Step::Kind::Label, loop.break_label);
    }

    // ---- C++
    void bodies_of_the_frame(const CppFrame& frame) {
        if (!f_.scopes.empty()) throw NotTaken("a __try in a function that unwinds objects");
        f_.cpp_frame = true;
        f_.cpp_catches = !frame.handlers.empty();
        f_.self = symbol({Symbol::Kind::Declaration, &function_, nullptr, nullptr});
        f_.cpp_table = symbol({Symbol::Kind::Declaration, frame.table, nullptr, nullptr});
        apart_ = true;
        for (std::size_t i = 0; i < frame.cleanups.size(); ++i) {
            step(Step::Kind::Cleanup, static_cast<int>(i));
            inner(frame.cleanups[i]);
            step(Step::Kind::EndCleanup);
        }
        for (std::size_t i = 0; i < frame.handlers.size(); ++i) {
            step(Step::Kind::Catch, static_cast<int>(i)).has_try = frame.handlers[i].has_try;
            inner(frame.handlers[i].body);
            if (f_.body.back().kind != Step::Kind::EndCatch) throw NotTaken("a handler without an end");
        }
    }
    Node* numbered(Op op, int n, int size) {
        if (function_.frame == nullptr) throw NotTaken("a state of a function without any");
        Node* const v = make(op, WholeType::Void);
        v->value = n;
        v->size = size;
        return v;
    }

    // ---- __try
    // The blocks a jump may leave, and may not go into.
    struct Region {
        enum class Kind : std::uint8_t { Function, Try, Handler, Finally };
        int outer = -1;
        Kind kind = Kind::Function;
        int scope = -1;             // the __try around what stands here
    };
    // (`last`: a label at its end)
    void within(const Region& r, const Statement* s, int last = 0) {
        const int outer = std::exchange(region_, static_cast<int>(regions_.size()));
        regions_.push_back(r);
        inner(s);
        if (last != 0) step(Step::Kind::Label, last);
        region_ = outer;
    }
    // A __finally block runs as a function of its own on the same frame. Who leaves it by a jump gives ESP its value of before: the library's
    // __try keeps that at [EBP - 24].
    Node* stack_of_the_frame() {
        Node* const n = make(Op::InPlace, WholeType::Void);
        n->code = &kStackOfTheFrame;
        return n;
    }
    // The body in a scope of its own; it ends in the one around it.
    int try_body(const CompoundStatement* body, bool is_finally) {
        const int scope = static_cast<int>(f_.scopes.size()), outer = std::exchange(scope_, scope);
        f_.scopes.push_back({outer, is_finally});
        const int leave = new_label(), leave_before = std::exchange(leave_label_, leave);
        step(Step::Kind::SetScope, scope);
        within({region_, Region::Kind::Try, scope}, body, leave);
        leave_label_ = leave_before;
        scope_ = outer;
        step(Step::Kind::SetScope, outer);
        return scope;
    }
    void try_except(const TryExceptStatement* s) {
        const int scope = try_body(s->body, false), end = new_label();
        step(Step::Kind::Jump, end);
        step(Step::Kind::Filter, scope);
        const int handled = std::exchange(handled_, scope);
        in_filter_ = true;
        Node* const filter = cast(value(s->filter), WholeType::I32);
        in_filter_ = false;
        step(Step::Kind::FilterEnd, scope, filter);     // (the handler begins in the scope around it: the run-time library says so)
        within({region_, Region::Kind::Handler, scope_}, s->handler);
        handled_ = handled;
        step(Step::Kind::Label, end);
    }
    void try_finally(const TryFinallyStatement* s) {
        const int scope = try_body(s->body, true);
        step(Step::Kind::Finally, scope);
        const bool was_in = std::exchange(in_finally_, true);
        within({region_, Region::Kind::Finally, scope_}, s->handler);
        in_finally_ = was_in;
        step(Step::Kind::EndFinally);
    }
    static const InPlaceCode* code_of(const Step& s) { return s.value != nullptr && s.value->op == Op::InPlace ? s.value->code : nullptr; }
    // Whether `inner` is `outer` or within it; else a jump from it to there goes into a block.
    bool is_within(int inner, int outer) const {
        while (inner >= 0 && inner != outer) inner = regions_[static_cast<std::size_t>(inner)].outer;
        return inner == outer;
    }
    // A jump to a label of a block further out leaves those between: their __finally blocks are done first.
    void leave_scopes() {
        std::map<int, int> region_of;       // the labels
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            const Step& s = f_.body[i];
            if (s.kind == Step::Kind::Label) region_of[s.label] = regions_of_steps_[i];
            if (const InPlaceCode* c = code_of(s))
                for (const InPlaceCode::Label& l : c->labels) region_of[l.label] = regions_of_steps_[i];
        }
        const auto scope_of = [&](int region) { return regions_[static_cast<std::size_t>(region)].scope; };
        const auto goes_into = [&](int from, int to) {
            if (is_within(from, to)) return false;
            unit_.diagnostics.error(function_.at, 2705, "'" + *function_.name + "' : illegal jump into __try scope");
            return true;
        };
        std::vector<Step> body;
        const auto add = [&](Step::Kind kind, int label, Node* v = nullptr) {
            Step& s = body.emplace_back();
            s.kind = kind;
            s.label = label;
            s.value = v;
        };
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            Step& s = f_.body[i];
            const int now = regions_of_steps_[i];
            if (const InPlaceCode* c = code_of(s))
                for (const InPlaceCode::Patch& p : c->patches)
                    if (p.label >= 0 && region_of.at(p.label) != now && !goes_into(now, region_of.at(p.label))) throw NotTaken("a jump of _asm out of a __try");
            // (Microsoft's go straight to a case within a __try, which does not guard it then)
            if (s.kind == Step::Kind::Switch)
                for (const Case& c : s.cases)
                    for (int r = region_of.at(c.label); r != now; r = regions_[static_cast<std::size_t>(r)].outer)
                        if (regions_[static_cast<std::size_t>(r)].kind != Region::Kind::Try) throw NotTaken("a case in a handler");
            const bool jumps = s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch;
            const int to = jumps ? region_of.at(s.label) : now;
            if (to == now || goes_into(now, to)) {
                body.push_back(std::move(s));
                continue;
            }
            bool leaves_finally = false;
            for (int r = now; r != to; r = regions_[static_cast<std::size_t>(r)].outer) leaves_finally |= regions_[static_cast<std::size_t>(r)].kind == Region::Kind::Finally;
            if (!leaves_finally && scope_of(now) == scope_of(to)) {
                body.push_back(std::move(s));
                continue;
            }
            const int label = s.label, past = new_label();
            const bool has_test = s.kind == Step::Kind::Branch;
            if (has_test) {
                s.when = !s.when;
                s.label = past;
                body.push_back(std::move(s));
            }
            if (leaves_finally) add(Step::Kind::Evaluate, -1, stack_of_the_frame());
            if (scope_of(now) != scope_of(to)) add(Step::Kind::Unwind, scope_of(to));
            add(Step::Kind::Jump, label);
            if (has_test) add(Step::Kind::Label, past);
        }
        f_.body = std::move(body);
    }

    // ---- the first value of a variable in the frame
    Node* in_variable(const VariableDeclaration* v, int offset) {
        Node* const n = make(Op::LocalAddress, WholeType::U32);
        n->local = local(v);
        n->value = offset;
        return n;
    }
    void put_there(Node* at, WholeType type, Node* v, bool is_volatile = false, int size = 0) {
        Node* const n = make(Op::Assign, type, at, v);
        n->is_volatile = is_volatile;
        n->size = size;
        step(Step::Kind::Evaluate, -1, n);
    }
    void initialize(const VariableDeclaration* v) {
        const Initializer& i = *v->initializer;
        if (v->type->is_scalar() || (v->type->is_class() && i.kind == Initializer::Kind::Value)) {
            const WholeType type = type_of(v->type.type);
            return put_there(in_variable(v, 0), type, cast(value(i.value), type), v->type.qualifiers.is_volatile, type == WholeType::Record ? bytes_of(v->type) : 0);
        }
        int done = 0;
        put(v, v->type, i, 0, done);
        zeroes(v, done, bytes_of(v->type));
    }
    void zeroes(const VariableDeclaration* v, int from, int to) {
        constexpr int kMany = 32;
        if (to - from > kMany) {
            // rep stosd: EDI the place, ECX how many, EAX the 0
            const int words = (to - from) / 4;
            Node* const n = make(Op::InPlace, WholeType::Void);
            n->code = &kStoreWords;
            n->arguments = {in_variable(v, from), constant(WholeType::U32, static_cast<std::uint64_t>(words)), constant(WholeType::U32, 0)};
            step(Step::Kind::Evaluate, -1, n);
            from += words * 4;
        }
        while (from < to) {
            const int piece = to - from >= 4 && from % 4 == 0 ? 4 : to - from >= 2 && from % 2 == 0 ? 2 : 1;
            const WholeType type = piece == 4 ? WholeType::U32 : piece == 2 ? WholeType::U16 : WholeType::U8;
            put_there(in_variable(v, from), type, constant(type, 0));
            from += piece;
        }
    }
    // `done`: the bytes before it have their values.
    void put(const VariableDeclaration* v, QualifiedType type, const Initializer& i, int offset, int& done) {
        zeroes(v, done, offset);
        done = std::max(done, offset);
        if (i.kind == Initializer::Kind::List) {
            for (const Initializer::Element& e : i.elements) {
                const QualifiedType element = e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
                const int at = offset + (e.member != nullptr ? static_cast<int>(e.member->offset) : static_cast<int>(e.index) * bytes_of(element));
                if (e.member == nullptr || !e.member->is_bit_field) {
                    put(v, element, *e.value, at, done);
                    continue;
                }
                const int end = at + bytes_of(element);
                zeroes(v, done, end);
                done = std::max(done, end);
                const WholeType as_type = type_of(element.type);
                Node* const bits = make(Op::BitField, as_type, in_variable(v, at));
                bits->start = e.member->bit_offset;
                bits->width = e.member->bit_width;
                put_there(bits, as_type, cast(value(e.value->value), as_type));
            }
            return;
        }
        if (const auto* t = as<TextExpression>(i.value); t != nullptr && type->kind == TypeKind::Array) {
            const int size = std::min(bytes_of(type), static_cast<int>(t->bytes.size()));
            Node* const from = make(Op::Load, WholeType::Record, address(t));
            from->size = size;
            put_there(in_variable(v, offset), WholeType::Record, from, false, size);
            done = offset + size;
            return;
        }
        const WholeType as_type = type_of(type.type);
        put_there(in_variable(v, offset), as_type, cast(value(i.value), as_type), false, as_type == WholeType::Record ? bytes_of(type) : 0);
        done = offset + bytes_of(type);
    }

    static const InPlaceCode kStoreWords, kStackOfTheFrame;

    Unit& unit_;
    const TypeTable& types_;
    const Target& target_;
    const FunctionDeclaration& function_;
    std::unique_ptr<LoweredWhole> out_;
    Function& f_;
    std::map<const LabelDeclaration*, int> named_labels_;
    std::map<const CaseStatement*, int> cases_;
    Loop* loops_ = nullptr;
    int labels_ = 0;
    int line_ = 0;              // of the statement whose first step is not made yet
    int block_ = 0;             // of the code that is made now (LoweredWhole::blocks)
    int scope_ = -1;            // the __try around this
    int handled_ = -1;          // the one whose filter or handler this is
    int leave_label_ = 0;
    std::vector<Region> regions_ = std::vector<Region>(1);
    int region_ = 0;
    std::vector<int> regions_of_steps_;     // of f_.body
    bool in_filter_ = false, in_finally_ = false;
    bool apart_ = false;        // in a body of the CppFrame
};

const InPlaceCode WholeLowering::kStoreWords = [] {
    InPlaceCode c;
    c.bytes = {0xF3, 0xAB};
    c.arguments = {codegen32::bit(codegen32::EDI), codegen32::bit(codegen32::ECX), codegen32::bit(codegen32::EAX)};
    return c;
}();
// mov esp,[ebp-24]
const InPlaceCode WholeLowering::kStackOfTheFrame = [] {
    InPlaceCode c;
    c.bytes = {0x8B, 0x65, 0xE8};
    return c;
}();

}  // namespace

std::unique_ptr<LoweredWhole> lower_whole(Unit& unit, const FunctionDeclaration& function) { return WholeLowering(unit, function).run(); }

}  // namespace cb::build::front
